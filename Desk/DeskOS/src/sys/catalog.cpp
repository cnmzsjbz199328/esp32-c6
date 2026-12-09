#include "catalog.h"

#include <Arduino.h>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/ecp.h>
#include <mbedtls/sha256.h>
#include <string.h>
#include <time.h>

#include <new>

#include "../core/pkg.h"
#include "../rt/runtime.h"
#include "appsvc.h"
#include "bus.h"
#include "net.h"
#include "settings.h"

namespace sys {
namespace {

constexpr int kTimeoutMs = 8000;
enum class Job : uint8_t { None, Refresh, Install };

SemaphoreHandle_t s_mu = nullptr;
TaskHandle_t s_task = nullptr;
volatile Job s_job = Job::None;
char s_job_arg[41] = "";
desk::Catalog *s_cat = nullptr;  // verified catalog (heap, allocated on first good fetch)
CatalogView s_view = {};

struct Lock {
    Lock() { xSemaphoreTake(s_mu, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_mu); }
};

void setMessage(const char *fmt, const char *a = "", const char *b = "") {
    Lock l;
    snprintf(s_view.message, sizeof(s_view.message), fmt, a, b);
}

uint32_t fnv(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

bool hexToBytes(const char *hex, uint8_t *out, size_t n) {
    if (strlen(hex) != 2 * n) return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned v;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

bool verifySig(const uint8_t *msg, size_t len, const uint8_t *sig, size_t sig_len, const uint8_t pub[65]) {
    uint8_t hash[32];
    if (mbedtls_sha256(msg, len, hash, 0) != 0) return false;
    mbedtls_ecdsa_context ctx;
    mbedtls_ecdsa_init(&ctx);
    int rc = mbedtls_ecp_group_load(&ctx.MBEDTLS_PRIVATE(grp), MBEDTLS_ECP_DP_SECP256R1);
    if (rc == 0) rc = mbedtls_ecp_point_read_binary(&ctx.MBEDTLS_PRIVATE(grp), &ctx.MBEDTLS_PRIVATE(Q), pub, 65);
    if (rc == 0) rc = mbedtls_ecp_check_pubkey(&ctx.MBEDTLS_PRIVATE(grp), &ctx.MBEDTLS_PRIVATE(Q));
    if (rc == 0) rc = mbedtls_ecdsa_read_signature(&ctx, hash, sizeof(hash), sig, sig_len);
    mbedtls_ecdsa_free(&ctx);
    return rc == 0;
}

// Streams an HTTP GET. sink(data, n) returns false to abort. Fails on non-200,
// a body longer than max, or fewer bytes than Content-Length (truncation).
template <typename Sink>
bool httpGet(const char *url, uint32_t max, uint32_t *got, Sink sink, char *err, size_t errlen) {
    esp_http_client_config_t cfg = {};
    cfg.url = url;
    cfg.timeout_ms = kTimeoutMs;
    cfg.buffer_size = 1024;
    cfg.disable_auto_redirect = true;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return snprintf(err, errlen, "http client init failed"), false;
    bool ok = false;
    *got = 0;
    do {
        if (esp_http_client_open(c, 0) != ESP_OK) { snprintf(err, errlen, "cannot connect"); break; }
        const int64_t len = esp_http_client_fetch_headers(c);
        const int status = esp_http_client_get_status_code(c);
        if (status != 200) { snprintf(err, errlen, "HTTP %d", status); break; }
        if (len > (int64_t)max) { snprintf(err, errlen, "response larger than %u bytes", (unsigned)max); break; }
        static uint8_t buf[1024];  // only the netjob task calls httpGet; keep it off the stack
        bool failed = false;
        for (;;) {
            const int n = esp_http_client_read(c, (char *)buf, sizeof(buf));
            if (n < 0) { snprintf(err, errlen, "read error/timeout"); failed = true; break; }
            if (n == 0) break;
            if (*got + (uint32_t)n > max) { snprintf(err, errlen, "response larger than %u bytes", (unsigned)max); failed = true; break; }
            if (!sink(buf, (size_t)n)) { snprintf(err, errlen, "rejected while receiving"); failed = true; break; }
            *got += (uint32_t)n;
        }
        if (failed) break;
        if (len > 0 && (int64_t)*got != len) { snprintf(err, errlen, "connection closed early (%u of %u bytes)", (unsigned)*got, (unsigned)len); break; }
        ok = true;
    } while (false);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return ok;
}

void doRefresh() {
    const Settings st = settingsGet();
    uint8_t pub[65];
    if (!st.catalog_url[0] || !hexToBytes(st.catalog_key, pub, sizeof(pub)) || pub[0] != 0x04) {
        setMessage("Set the catalog URL and public key in Settings first");
        return;
    }
    if (netStatus().state != NetState::Connected) { setMessage("Wi-Fi is not connected"); return; }
    char *json = (char *)malloc(desk::kCatalogMax);
    uint8_t sig[80];
    desk::Catalog *cat = new (std::nothrow) desk::Catalog();
    char err[96] = "";
    do {
        if (!json || !cat) { setMessage("out of memory"); break; }
        uint32_t jlen = 0, slen = 0;
        if (!httpGet(st.catalog_url, desk::kCatalogMax, &jlen,
                     [&](const uint8_t *d, size_t n) { memcpy(json + jlen, d, n); return true; }, err, sizeof(err))) {
            setMessage("Catalog download failed: %s", err);
            break;
        }
        char sig_url[sizeof(st.catalog_url) + 8];
        snprintf(sig_url, sizeof(sig_url), "%s.sig", st.catalog_url);
        if (!httpGet(sig_url, sizeof(sig), &slen,
                     [&](const uint8_t *d, size_t n) { memcpy(sig + slen, d, n); return true; }, err, sizeof(err))) {
            setMessage("Signature download failed: %s", err);
            break;
        }
        if (!verifySig((const uint8_t *)json, jlen, sig, slen, pub)) {
            setMessage("Signature does not match the configured key: catalog NOT trusted");
            Serial.println("[CAT] signature check FAILED");
            break;
        }
        if (!desk::catalogParse(json, jlen, cat, err, sizeof(err))) { setMessage("Catalog rejected: %s", err); break; }
        // Rollback protection: never accept an older seq than seen for this key.
        const uint32_t kh = fnv(st.catalog_key);
        uint32_t best = nvsGetU32("cat_kh", 0) == kh ? nvsGetU32("cat_seq", 0) : 0;
        if (cat->seq < best) {
            char a[16], b[16];
            snprintf(a, sizeof(a), "%u", (unsigned)cat->seq), snprintf(b, sizeof(b), "%u", (unsigned)best);
            setMessage("Catalog seq %s is older than %s already seen (rollback refused)", a, b);
            Serial.printf("[CAT] rollback refused: seq %u < %u\n", (unsigned)cat->seq, (unsigned)best);
            break;
        }
        nvsPutU32("cat_kh", kh);
        nvsPutU32("cat_seq", cat->seq);
        {
            Lock l;
            delete s_cat;
            s_cat = cat;
            cat = nullptr;
            s_view.verified = true;
            s_view.seq = s_cat->seq;
            s_view.fetched = (uint32_t)time(nullptr) > 1700000000u ? (uint32_t)time(nullptr) : 0;
            snprintf(s_view.name, sizeof(s_view.name), "%s", s_cat->name);
            snprintf(s_view.url, sizeof(s_view.url), "%s", st.catalog_url);
            snprintf(s_view.message, sizeof(s_view.message), "%d apps, signature verified (seq %u)", s_cat->n,
                     (unsigned)s_cat->seq);
        }
        Serial.printf("[CAT] verified catalog seq %u, %d apps\n", (unsigned)s_view.seq, s_view.verified ? s_cat->n : 0);
        busPost(Cmd::AppsChanged, "");  // store screens refresh their lists
    } while (false);
    free(json);
    delete cat;
}

void doInstall(const char *id) {
    desk::CatEntry e;
    bool found = false;
    {
        Lock l;
        for (int i = 0; s_cat && i < s_cat->n; ++i)
            if (strcmp(s_cat->apps[i].id, id) == 0) e = s_cat->apps[i], found = true;
    }
    if (!found) { setMessage("%s is not in the verified catalog", id); return; }
    if (e.api > rt::kApiVersion) { setMessage("%s needs a newer device API", id); return; }
    const Settings st = settingsGet();
    char url[sizeof(st.catalog_url) + desk::kCatalogUrlMax + 2];
    if (!desk::catalogResolve(st.catalog_url, e.url, url, sizeof(url))) { setMessage("bad package URL for %s", id); return; }
    {
        Lock l;
        snprintf(s_view.job_id, sizeof(s_view.job_id), "%s", id);
        s_view.job_got = 0, s_view.job_total = e.size;
        snprintf(s_view.message, sizeof(s_view.message), "Downloading %s %s", e.id, e.version);
    }
    InstallResult res;
    InstallSession s;
    char err[96] = "";
    bool ok = s.begin("catalog", e.sha, &res, e.size);
    if (ok) {
        uint32_t got = 0;
        ok = httpGet(url, e.size, &got,
                     [&](const uint8_t *d, size_t n) {
                         if (!s.write(d, n)) return false;
                         Lock l;
                         s_view.job_got += n;
                         return true;
                     },
                     err, sizeof(err));
        if (ok && got != e.size) ok = false, snprintf(err, sizeof(err), "size %u differs from catalog %u", (unsigned)got, (unsigned)e.size);
        if (ok) ok = s.finish();
        else s.abort(err);
    }
    Serial.printf("[CAT] install %s %s: %s %s\n", e.id, e.version, ok ? "OK" : "FAILED", ok ? "" : (res.msg[0] ? res.msg : err));
    Lock l;
    s_view.job_id[0] = 0;
    if (ok) snprintf(s_view.message, sizeof(s_view.message), "Installed %s %s", e.id, e.version);
    else snprintf(s_view.message, sizeof(s_view.message), "%s: %s (nothing changed)", e.id, res.msg[0] ? res.msg : err);
}

void task(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const Job j = s_job;
        char arg[41];
        {
            Lock l;
            snprintf(arg, sizeof(arg), "%s", s_job_arg);
            s_view.busy = true;
        }
        if (j == Job::Refresh) doRefresh();
        else if (j == Job::Install) doInstall(arg);
        Serial.printf("[CAT] job done, netjob stack free=%u B\n", (unsigned)uxTaskGetStackHighWaterMark(nullptr));
        Lock l;
        s_view.busy = false;
        s_job = Job::None;
    }
}

bool request(Job j, const char *arg) {
    if (!s_task || !s_mu) return false;
    {
        Lock l;
        if (s_job != Job::None) return false;
        s_job = j;
        snprintf(s_job_arg, sizeof(s_job_arg), "%s", arg ? arg : "");
    }
    xTaskNotifyGive(s_task);
    return true;
}

}  // namespace

void catalogBegin() {
    s_mu = xSemaphoreCreateMutex();
    const Settings st = settingsGet();
    s_view.configured = st.catalog_url[0] && strlen(st.catalog_key) == 130;
    snprintf(s_view.url, sizeof(s_view.url), "%s", st.catalog_url);
    // 8 KB overflowed on the first device install (2026-12-07: esp_http_client +
    // installer/LittleFS write path + ECDSA); 16 KB, high-water mark logged per job.
    xTaskCreate(task, "netjob", 16384, nullptr, 1, &s_task);
}

bool catalogRunning() { return s_task != nullptr && s_mu != nullptr; }

CatalogView catalogView() {
    if (!s_mu) {  // service not started (safe mode / failed reset)
        CatalogView v = {};
        snprintf(v.message, sizeof(v.message), "Catalog service is off");
        return v;
    }
    Lock l;
    CatalogView v = s_view;
    const Settings st = settingsGet();
    v.configured = st.catalog_url[0] && strlen(st.catalog_key) == 130;
    if (!v.verified) snprintf(v.url, sizeof(v.url), "%s", st.catalog_url);
    return v;
}

int catalogCopyApps(desk::CatEntry *out, int max) {
    if (!s_mu) return 0;
    Lock l;
    int n = 0;
    for (; s_cat && n < s_cat->n && n < max; ++n) out[n] = s_cat->apps[n];
    return n;
}

bool catalogRequestRefresh() { return request(Job::Refresh, nullptr); }

bool catalogRequestInstall(const char *id) {
    if (!s_mu) return false;
    {
        Lock l;
        bool found = false;
        for (int i = 0; s_cat && i < s_cat->n; ++i) found |= strcmp(s_cat->apps[i].id, id) == 0;
        if (!found) return false;
    }
    return request(Job::Install, id);
}

}  // namespace sys
