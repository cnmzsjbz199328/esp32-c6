#include "web.h"

#include <Arduino.h>
#include <WiFi.h>
#include <cJSON.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <ctype.h>
#include <stdarg.h>
#include <string.h>

#include <new>

#include "../app/host.h"
#include "../core/paths.h"
#include "../core/timezone.h"
#include "catalog.h"
#include "../core/repo.h"
#include "../hal/buttons.h"
#include "../rt/runtime.h"
#include "appsvc.h"
#include "auth.h"
#include "bus.h"
#include "clock.h"
#include "ota.h"
#include "timer.h"
#include "net.h"
#include "settings.h"
#include "storage.h"
#include "web_page.h"

namespace sys {

namespace {

httpd_handle_t s_server = nullptr;

// ---------------------------------------------------------------- JSON out
class Json {
public:
    explicit Json(size_t cap) : cap_(cap) { buf_ = static_cast<char *>(malloc(cap)), n_ = 0; if (buf_) buf_[0] = 0; }
    ~Json() { free(buf_); }
    bool ok() const { return buf_ != nullptr && !overflow_; }
    const char *c_str() const { return buf_ ? buf_ : "{}"; }
    size_t len() const { return n_; }
    void raw(const char *s) { add(s, strlen(s)); }
    void f(const char *fmt, ...) {
        if (!buf_) return;
        va_list ap;
        va_start(ap, fmt);
        const int w = vsnprintf(buf_ + n_, cap_ - n_, fmt, ap);
        va_end(ap);
        if (w < 0 || (size_t)w >= cap_ - n_) overflow_ = true, n_ = cap_ - 1;
        else n_ += (size_t)w;
    }
    void str(const char *s) {
        raw("\"");
        for (; s && *s; ++s) {
            const unsigned char c = (unsigned char)*s;
            if (c == '"' || c == '\\') {
                char e[3] = {'\\', (char)c, 0};
                raw(e);
            } else if (c < 0x20) {
                f("\\u%04x", c);
            } else {
                add(s, 1);
            }
        }
        raw("\"");
    }
    void key(const char *k) {
        str(k);
        raw(":");
    }
    void kstr(const char *k, const char *v) { key(k), str(v), raw(","); }
    void kint(const char *k, long long v) { key(k), f("%lld,", v); }
    void kbool(const char *k, bool v) { key(k), raw(v ? "true," : "false,"); }
    void close(char c) {  // replace a trailing comma with c
        if (n_ && buf_[n_ - 1] == ',') buf_[--n_] = 0;
        char s[2] = {c, 0};
        raw(s);
    }

private:
    void add(const char *s, size_t n) {
        if (!buf_) return;
        if (n_ + n >= cap_) {
            overflow_ = true;
            return;
        }
        memcpy(buf_ + n_, s, n);
        n_ += n;
        buf_[n_] = 0;
    }
    char *buf_;
    size_t cap_, n_;
    bool overflow_ = false;
};

esp_err_t sendJson(httpd_req_t *req, const char *status, const char *body) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, body);
}

esp_err_t sendErr(httpd_req_t *req, const char *status, const char *code, const char *msg) {
    Json j(400);
    j.raw("{");
    j.kbool("ok", false);
    j.kstr("error", code);
    j.kstr("message", msg);
    j.close('}');
    return sendJson(req, status, j.c_str());
}

bool authed(httpd_req_t *req) {
    char tok[48];
    if (httpd_req_get_hdr_value_str(req, "X-Desk-Token", tok, sizeof(tok)) != ESP_OK) return false;
    return authCheck(tok);
}

#define REQUIRE_AUTH(req) \
    if (!authed(req)) return sendErr(req, "401 Unauthorized", "unauthorized", "pair this phone first")

bool queryParam(httpd_req_t *req, const char *key, char *out, size_t cap) {
    char q[160];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) return false;
    return httpd_query_key_value(q, key, out, cap) == ESP_OK;
}

// Reads a small body (JSON). Returns a malloc'd NUL-terminated buffer or null.
char *readBody(httpd_req_t *req, size_t max) {
    if (req->content_len == 0 || req->content_len > max) return nullptr;
    char *b = static_cast<char *>(malloc(req->content_len + 1));
    if (!b) return nullptr;
    size_t got = 0;
    int retries = 0;
    while (got < req->content_len) {
        const int r = httpd_req_recv(req, b + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++retries < 3) continue;
        if (r <= 0) {
            free(b);
            return nullptr;
        }
        got += (size_t)r;
    }
    b[got] = 0;
    return b;
}

const char *jstr(const cJSON *o, const char *k) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : nullptr;
}

// ---------------------------------------------------------------- handlers

esp_err_t hIndex(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, reinterpret_cast<const char *>(kWebPage), kWebPageLen);
}

esp_err_t hInfo(httpd_req_t *req) {
    const NetStatus n = netStatus();
    Json j(400);
    j.raw("{");
    j.kstr("product", "C6 Desk");
    j.kstr("fw", kFirmwareVersion);
    j.kint("api", rt::kApiVersion);
    j.kbool("ap", n.ap_on);
    j.kbool("online", n.state == NetState::Connected);
    j.kint("paired_phones", authTokenCount());
    j.kbool("authorized", authed(req));
    j.close('}');
    return sendJson(req, "200 OK", j.c_str());
}

esp_err_t hPairStart(httpd_req_t *req) {
    if (!authStartPairing(millis())) return sendErr(req, "429 Too Many Requests", "locked", "too many wrong codes, wait a minute");
    busPost(Cmd::ShowPairCode);
    return sendJson(req, "200 OK", "{\"ok\":true,\"expires_s\":120}");
}

esp_err_t hPair(httpd_req_t *req) {
    char *body = readBody(req, 256);
    cJSON *o = body ? cJSON_Parse(body) : nullptr;
    free(body);
    const char *code = o ? jstr(o, "code") : nullptr;
    char token[33];
    const PairResult r = code ? authPair(code, token, millis()) : PairResult::Wrong;
    cJSON_Delete(o);
    switch (r) {
        case PairResult::Ok: {
            busPost(Cmd::Toast, "Phone paired");
            Serial.println("[WEB] phone paired");  // never the token
            char out[80];
            snprintf(out, sizeof(out), "{\"ok\":true,\"token\":\"%s\"}", token);
            memset(token, 0, sizeof(token));
            return sendJson(req, "200 OK", out);
        }
        case PairResult::NoWindow: return sendErr(req, "410 Gone", "no_code", "no pairing code is shown; request a new one");
        case PairResult::Locked: return sendErr(req, "429 Too Many Requests", "locked", "too many wrong codes, wait a minute");
        default: return sendErr(req, "403 Forbidden", "wrong_code", "wrong code");
    }
}

esp_err_t hStatus(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    const DeviceStatus s = statusGet();
    const NetStatus n = netStatus();
    const Settings st = settingsGet();
    Json j(1400);
    j.raw("{");
    j.kstr("fw", kFirmwareVersion);
    j.kint("api", rt::kApiVersion);
    j.key("ota"), j.raw("{");
    j.kstr("slot", otaRunningSlot());
    j.kstr("state", otaRunningState());
    j.close('}'), j.raw(",");
    j.kint("uptime_s", s.uptime_s);
    j.key("heap"), j.f("{\"free\":%u,\"max_alloc\":%u,\"min_free\":%u},", (unsigned)s.free_heap,
                      (unsigned)s.max_alloc, (unsigned)s.min_free);
    j.key("fs"), j.f("{\"total\":%llu,\"used\":%llu},", (unsigned long long)fsTotal(), (unsigned long long)fsUsed());
    j.key("net"), j.raw("{");
    j.kstr("state", netStateName(n.state));
    j.kstr("ssid", n.ssid);
    j.kstr("ip", n.ip);
    j.kint("rssi", n.rssi);
    j.kbool("ap_on", n.ap_on);
    j.kstr("ap_ssid", n.ap_ssid);
    j.kstr("ap_ip", n.ap_ip);
    j.kstr("error", n.last_error);
    j.close('}'), j.raw(",");
    j.key("time"), j.raw("{");
    j.kbool("valid", clockValid());
    j.kstr("source", clockSourceName());
    j.kint("unix", clockUnix());
    j.kint("last_sync", clockLastSyncUnix());
    j.kstr("tz", st.tz);
    j.kstr("tz_name", st.tz_name);
    struct tm local;
    char local_text[40] = "";
    const bool local_valid = clockLocal(&local);
    if (local_valid) strftime(local_text, sizeof(local_text), "%Y-%m-%dT%H:%M:%S%z", &local);
    j.kstr("local", local_text);
    j.kbool("dst", local_valid && local.tm_isdst > 0);
    j.close('}'), j.raw(",");
    j.key("app"), j.raw("{");
    j.kstr("id", s.app_id);
    j.kstr("state", s.app_state);
    j.kint("fps10", s.app_fps10);
    j.kint("update_us", s.app_update_us);
    j.kint("draw_us", s.app_draw_us);
    j.kint("flush_us", s.app_flush_us);
    j.kint("mem", s.app_mem);
    j.kint("mem_limit", s.app_mem_limit);
    j.close('}'), j.raw(",");
    j.kstr("screen", s.screen);
    j.kint("brightness", s.brightness);
    j.kbool("dimmed", s.dimmed);
    if (s.timer_json[0]) j.key("timer"), j.raw(s.timer_json), j.raw(",");
    const BootInfo &b = bootInfo();
    j.key("boot"), j.raw("{");
    j.kstr("reason", b.reason_name);
    j.kstr("crashed_app", b.crashed_app);
    j.kbool("safe_mode", b.safe_mode);
    j.close('}');
    j.close('}');
    return sendJson(req, j.ok() ? "200 OK" : "500 Internal Server Error", j.c_str());
}

esp_err_t hApps(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char (*ids)[41] = static_cast<char (*)[41]>(malloc(sizeof(char[41]) * desk::kAppsMax));
    desk::Manifest *m = new desk::Manifest();
    Json j(12 * 1024);
    if (!ids || !m || !j.ok()) {
        free(ids);
        delete m;
        return sendErr(req, "500 Internal Server Error", "memory", "out of memory");
    }
    const int n = desk::repoList(kFsRoot, ids, desk::kAppsMax);
    j.raw("{\"apps\":[");
    for (int i = 0; i < n; ++i) {
        desk::AppMeta meta;
        if (!desk::repoLoad(kFsRoot, ids[i], m, &meta)) continue;
        char p[96];
        snprintf(p, sizeof(p), "%s/apps/%s", kFsRoot, ids[i]);
        const uint64_t prog = desk::dirBytes(p);
        snprintf(p, sizeof(p), "%s/data/%s", kFsRoot, ids[i]);
        const uint64_t data = desk::dirBytes(p);
        char err[64];
        const size_t elen = desk::repoReadErrors(kFsRoot, ids[i], err, sizeof(err));
        j.raw("{");
        j.kstr("id", m->id);
        j.kstr("name", m->name);
        j.kstr("version", m->version);
        j.kint("api", m->api);
        j.kstr("category", m->category);
        j.kbool("led", (m->caps & desk::kCapLed) != 0);
        j.kint("mem_kb", m->mem_kb);
        j.kint("storage_kb", m->storage_kb);
        j.kstr("desc", m->desc);
        j.kstr("author", m->author);
        j.kstr("source", meta.source);
        j.kstr("sha256", meta.sha);
        j.kint("program_bytes", (long long)prog);
        j.kint("data_bytes", (long long)data);
        j.kint("crashes", appCrashCount(m->id));
        j.kbool("has_errors", elen > 0);
        j.kbool("builtin", builtinFind(m->id) != nullptr);
        j.kbool("running", strcmp(statusGet().app_id, m->id) == 0);
        j.close('}');
        j.raw(",");
    }
    j.close(']');
    j.raw(",\"builtin\":[");
    for (int i = 0; i < builtinCount(); ++i) {
        j.str(builtinAt(i)->id);
        j.raw(",");
    }
    j.close(']');
    j.f(",\"fs\":{\"total\":%llu,\"used\":%llu},", (unsigned long long)fsTotal(), (unsigned long long)fsUsed());
    j.f("\"limits\":{\"pkg_max\":%u,\"apps_max\":%d,\"files_max\":%d,\"file_max\":%u,\"api\":%d}}",
        (unsigned)desk::kPkgMax, desk::kAppsMax, desk::kPkgFilesMax, (unsigned)desk::kPkgFileMax, rt::kApiVersion);
    free(ids);
    delete m;
    return sendJson(req, j.ok() ? "200 OK" : "500 Internal Server Error", j.c_str());
}

const char *statusFor(desk::InstErr e) {
    switch (e) {
        case desk::InstErr::None: return "200 OK";
        case desk::InstErr::TooLarge: return "413 Payload Too Large";
        case desk::InstErr::Space: return "507 Insufficient Storage";
        case desk::InstErr::Busy:
        case desk::InstErr::Downgrade: return "409 Conflict";
        case desk::InstErr::Io: return "500 Internal Server Error";
        default: return "400 Bad Request";
    }
}

esp_err_t sendInstall(httpd_req_t *req, const InstallResult &r) {
    Json j(600);
    j.raw("{");
    j.kbool("ok", r.ok);
    j.kstr("error", r.ok ? "" : desk::instErrName(r.err));
    j.kstr("message", r.msg);
    j.kstr("id", r.id);
    j.kstr("name", r.name);
    j.kstr("version", r.version);
    j.kstr("old_version", r.old_version);
    j.kbool("replaced", r.replaced);
    j.kint("bytes", r.bytes);
    j.kint("ms", r.ms);
    j.close('}');
    return sendJson(req, statusFor(r.err), j.c_str());
}

esp_err_t hInstall(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    InstallResult res;
    if (req->content_len == 0) return sendErr(req, "411 Length Required", "empty", "empty upload");
    if (req->content_len > desk::kPkgMax) {
        res.err = desk::InstErr::TooLarge;
        snprintf(res.msg, sizeof(res.msg), "package is %u bytes, the limit is %u", (unsigned)req->content_len,
                 (unsigned)desk::kPkgMax);
        Serial.printf("[STORE] rejected upload of %u bytes (limit %u)\n", (unsigned)req->content_len,
                      (unsigned)desk::kPkgMax);
        return sendInstall(req, res);
    }
    InstallSession s;
    if (!s.begin("local", nullptr, &res, req->content_len)) return sendInstall(req, res);
    char *buf = static_cast<char *>(malloc(1536));
    if (!buf) {
        s.abort("out of memory");
        return sendInstall(req, res);
    }
    size_t left = req->content_len;
    int timeouts = 0;
    bool alive = true;
    while (left > 0) {
        const int r = httpd_req_recv(req, buf, left < 1536 ? left : 1536);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts <= 3) continue;
        }
        if (r <= 0) {
            s.abort("upload interrupted (connection closed or timed out)");
            alive = false;
            break;
        }
        timeouts = 0;
        left -= (size_t)r;
        if (!s.write(buf, (size_t)r)) {
            // Rejected (result already filled). Drain the rest so the client
            // reads our JSON answer instead of a connection reset.
            while (left > 0) {
                const int d = httpd_req_recv(req, buf, left < 1536 ? left : 1536);
                if (d == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 3) continue;
                if (d <= 0) break;
                left -= (size_t)d;
            }
            left = 1;  // do not finish()
            break;
        }
    }
    free(buf);
    if (alive && left == 0) s.finish();
    if (!alive) return ESP_FAIL;  // socket is gone; nothing to answer
    return sendInstall(req, res);
}

esp_err_t hUninstall(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char id[48], keep[8] = "0";
    if (!queryParam(req, "id", id, sizeof(id)) || !desk::validAppId(id))
        return sendErr(req, "400 Bad Request", "bad_id", "missing or invalid id");
    queryParam(req, "keep_data", keep, sizeof(keep));
    char err[96];
    if (!uninstallApp(id, keep[0] == '1', err, sizeof(err))) return sendErr(req, "409 Conflict", "uninstall_failed", err);
    return sendJson(req, "200 OK", "{\"ok\":true}");
}

esp_err_t hInstallBuiltin(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char id[48];
    if (!queryParam(req, "id", id, sizeof(id)) || !desk::validAppId(id) || !builtinFind(id))
        return sendErr(req, "400 Bad Request", "bad_id", "not a built-in app");
    InstallResult r;
    if (!restoreBuiltin(id, &r)) return sendErr(req, "409 Conflict", "install_failed", r.msg[0] ? r.msg : "install failed");
    char out[160];
    snprintf(out, sizeof(out), "{\"ok\":true,\"message\":\"Reinstalled %s %s\"}", r.id, r.version);
    return sendJson(req, "200 OK", out);
}

esp_err_t hCatalog(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    const CatalogView v = catalogView();
    desk::CatEntry *apps = new (std::nothrow) desk::CatEntry[desk::kCatalogAppsMax];
    desk::Manifest *m = new (std::nothrow) desk::Manifest();
    Json j(14 * 1024);
    if (!apps || !m || !j.ok()) {
        delete[] apps;
        delete m;
        return sendErr(req, "500 Internal Server Error", "memory", "out of memory");
    }
    const int n = catalogCopyApps(apps, desk::kCatalogAppsMax);
    j.raw("{");
    j.kbool("configured", v.configured);
    j.kbool("verified", v.verified);
    j.kbool("busy", v.busy);
    j.kint("fetched", v.fetched);
    j.kint("seq", v.seq);
    j.kstr("url", v.url);
    j.kstr("name", v.name);
    j.kstr("message", v.message);
    j.key("job"), j.raw("{");
    j.kstr("id", v.job_id);
    j.kint("got", v.job_got);
    j.kint("total", v.job_total);
    j.close('}'), j.raw(",");
    j.key("apps"), j.raw("[");
    for (int i = 0; i < n; ++i) {
        const desk::CatEntry &e = apps[i];
        desk::AppMeta meta;
        const bool inst = desk::repoLoad(kFsRoot, e.id, m, &meta);
        j.raw("{");
        j.kstr("id", e.id);
        j.kstr("name", e.name);
        j.kstr("version", e.version);
        j.kstr("category", e.category);
        j.kstr("desc", e.desc);
        j.kint("size", e.size);
        j.kint("api", e.api);
        j.kstr("installed", inst ? m->version : "");
        j.kbool("compatible", e.api <= rt::kApiVersion);
        j.kstr("state", !inst ? "new" : (e.vnum > m->vnum ? "update" : "installed"));
        j.close('}'), j.raw(",");
    }
    j.close(']');
    j.raw("}");
    delete[] apps;
    delete m;
    return sendJson(req, "200 OK", j.c_str());
}

esp_err_t hCatalogRefresh(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    if (!catalogRequestRefresh()) return sendErr(req, "409 Conflict", "busy", "the catalog service is busy or off");
    return sendJson(req, "202 Accepted", "{\"ok\":true,\"message\":\"Fetching the catalog\"}");
}

esp_err_t hCatalogInstall(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char id[48];
    if (!queryParam(req, "id", id, sizeof(id)) || !desk::validAppId(id))
        return sendErr(req, "400 Bad Request", "bad_id", "missing or invalid id");
    if (!catalogRequestInstall(id))
        return sendErr(req, "409 Conflict", "busy", "not in the verified catalog, or another job is running");
    return sendJson(req, "202 Accepted", "{\"ok\":true,\"message\":\"Downloading on the device\"}");
}

esp_err_t hLaunch(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char id[48];
    if (!queryParam(req, "id", id, sizeof(id)) || !desk::repoInstalled(kFsRoot, id))
        return sendErr(req, "404 Not Found", "not_installed", "no such app");
    busPost(Cmd::Launch, id);
    return sendJson(req, "200 OK", "{\"ok\":true}");
}

esp_err_t hErrors(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char id[48];
    if (!queryParam(req, "id", id, sizeof(id)) || !desk::validAppId(id))
        return sendErr(req, "400 Bad Request", "bad_id", "missing or invalid id");
    char *buf = static_cast<char *>(malloc(2048));
    if (!buf) return sendErr(req, "500 Internal Server Error", "memory", "out of memory");
    desk::repoReadErrors(kFsRoot, id, buf, 2048);
    Json j(4096);
    j.raw("{\"id\":");
    j.str(id);
    j.raw(",\"errors\":");
    j.str(buf);
    free(buf);
    j.raw("}");
    return sendJson(req, "200 OK", j.c_str());
}

esp_err_t hLog(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char *buf = static_cast<char *>(malloc(2300));
    if (!buf) return sendErr(req, "500 Internal Server Error", "memory", "out of memory");
    app::recentLog(buf, 2300);
    Json j(5000);
    j.raw("{\"log\":");
    j.str(buf);
    j.raw("}");
    free(buf);
    return sendJson(req, "200 OK", j.c_str());
}

esp_err_t hKey(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char period[12] = {}, count[12] = {};
    if (queryParam(req, "measure_stop", count, sizeof(count))) {
        if (!hal::buttonsMeasureStop()) return sendErr(req, "409 Conflict", "busy", "input test queue full");
        return sendJson(req, "200 OK", "{\"ok\":true}");
    }
    if (queryParam(req, "period_ms", period, sizeof(period))) {
        char *end = nullptr;
        const long p = strtol(period, &end, 10);
        if (!end || *end || p < 20 || p > 1000 || !queryParam(req, "count", count, sizeof(count)))
            return sendErr(req, "400 Bad Request", "bad_measure", "period_ms=20..1000 and count=1..400");
        const long n = strtol(count, &end, 10);
        if (!end || *end || n < 1 || n > 400)
            return sendErr(req, "400 Bad Request", "bad_measure", "count=1..400");
        static uint32_t sequence = 0;
        if (!++sequence) ++sequence;
        if (!hal::buttonsMeasure(hal::KEY_A, (uint16_t)p, (uint16_t)n, sequence))
            return sendErr(req, "409 Conflict", "busy", "input test queue full");
        char reply[80];
        snprintf(reply, sizeof(reply), "{\"ok\":true,\"measurement\":%u}", (unsigned)sequence);
        return sendJson(req, "200 OK", reply);
    }
    char k[4], g[8];
    if (!queryParam(req, "k", k, sizeof(k)) || !queryParam(req, "g", g, sizeof(g)) || (k[0] != 'a' && k[0] != 'b') ||
        !strchr("clduL", g[0]))
        return sendErr(req, "400 Bad Request", "bad_key", "k=a|b g=click|long|down|up");
    char arg[3] = {k[0], g[0], 0};
    busPost(Cmd::Key, arg);
    return sendJson(req, "200 OK", "{\"ok\":true}");
}

void settingsJson(Json &j, const Settings &s) {
    char ssid[33] = "", pass[65] = "";
    const bool has = wifiCredsGet(ssid, sizeof(ssid), pass, sizeof(pass));
    memset(pass, 0, sizeof(pass));
    j.raw("{");
    j.kint("brightness", s.brightness);
    j.kint("dim_after_s", s.dim_after_s);
    j.kint("dim_level", s.dim_level);
    j.kint("led_max", s.led_max);
    j.kstr("tz", s.tz);
    j.kstr("tz_name", s.tz_name);
    j.kbool("clock_24h", s.clock_24h);
    j.kint("focus_min", s.focus_min);
    j.kint("short_min", s.short_min);
    j.kint("long_min", s.long_min);
    j.kint("cycle_len", s.cycle_len);
    j.kint("countdown_s", s.countdown_s);
    j.kbool("auto_next", s.auto_next);
    j.kstr("catalog_url", s.catalog_url);
    j.kstr("catalog_key", s.catalog_key);
    j.kstr("wifi_ssid", has ? ssid : "");
    j.close('}');
}

esp_err_t hGetSettings(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    Json j(1200);
    settingsJson(j, settingsGet());
    return sendJson(req, "200 OK", j.c_str());
}

bool readInt(const cJSON *o, const char *k, long lo, long hi, long *out) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (!v) return false;
    if (!cJSON_IsNumber(v) || v->valuedouble < lo || v->valuedouble > hi) return false;
    *out = (long)v->valuedouble;
    return true;
}

esp_err_t hPostSettings(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char *body = readBody(req, 2048);
    cJSON *o = body ? cJSON_Parse(body) : nullptr;
    free(body);
    if (!cJSON_IsObject(o)) {
        cJSON_Delete(o);
        return sendErr(req, "400 Bad Request", "bad_json", "expected a JSON object");
    }
    Settings s = settingsGet();
    long v;
    char bad[48] = "";
#define INT_FIELD(name, lo, hi)                                                             \
    if (cJSON_GetObjectItemCaseSensitive(o, #name)) {                                       \
        if (readInt(o, #name, lo, hi, &v)) s.name = (decltype(s.name))v;                   \
        else snprintf(bad, sizeof(bad), "%s out of range (%ld-%ld)", #name, (long)lo, (long)hi); \
    }
    INT_FIELD(brightness, 5, 100)
    INT_FIELD(dim_after_s, 0, 3600)
    INT_FIELD(dim_level, 0, 100)
    INT_FIELD(led_max, 0, 255)
    INT_FIELD(focus_min, 1, 120)
    INT_FIELD(short_min, 1, 60)
    INT_FIELD(long_min, 1, 90)
    INT_FIELD(cycle_len, 1, 12)
    INT_FIELD(countdown_s, 5, 6000)
#undef INT_FIELD
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(o, "clock_24h");
    if (cJSON_IsBool(b)) s.clock_24h = cJSON_IsTrue(b);
    b = cJSON_GetObjectItemCaseSensitive(o, "auto_next");
    if (cJSON_IsBool(b)) s.auto_next = cJSON_IsTrue(b);
    const char *tz = jstr(o, "tz");
    bool tz_changed = false;
    if (tz) {
        if (!desk::validPosixTz(tz)) snprintf(bad, sizeof(bad), "tz requires a valid offset and explicit DST rules");
        else snprintf(s.tz, sizeof(s.tz), "%s", tz), tz_changed = true;
    }
    const char *tzn = jstr(o, "tz_name");
    if (tzn) snprintf(s.tz_name, sizeof(s.tz_name), "%s", tzn);
    const char *cu = jstr(o, "catalog_url");
    if (cu) {
        if (cu[0] && strncmp(cu, "http://", 7) != 0) snprintf(bad, sizeof(bad), "catalog_url must start with http://");
        else snprintf(s.catalog_url, sizeof(s.catalog_url), "%s", cu);
    }
    const char *ck = jstr(o, "catalog_key");
    if (ck) {
        uint8_t raw[65];
        if (ck[0] && (!desk::fromHex(ck, raw, 65) || raw[0] != 0x04))
            snprintf(bad, sizeof(bad), "catalog_key must be 130 hex chars (04...)");
        else snprintf(s.catalog_key, sizeof(s.catalog_key), "%s", ck);
    }
    cJSON_Delete(o);
    if (bad[0]) return sendErr(req, "400 Bad Request", "bad_value", bad);
    if (!settingsPut(s)) return sendErr(req, "500 Internal Server Error", "nvs", "could not save settings");
    if (tz_changed) clockApplyTz(s.tz);
    busPost(Cmd::SettingsChanged);
    Json j(1200);
    settingsJson(j, settingsGet());
    return sendJson(req, "200 OK", j.c_str());
}

esp_err_t hWifi(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char *body = readBody(req, 512);
    cJSON *o = body ? cJSON_Parse(body) : nullptr;
    if (body) memset(body, 0, strlen(body)), free(body);
    const char *ssid = o ? jstr(o, "ssid") : nullptr;
    const char *pass = o ? jstr(o, "pass") : nullptr;
    if (!ssid || !ssid[0] || strlen(ssid) > 32 || (pass && strlen(pass) > 63) || (pass && pass[0] && strlen(pass) < 8)) {
        cJSON_Delete(o);
        return sendErr(req, "400 Bad Request", "bad_wifi", "SSID 1-32 chars, password empty or 8-63 chars");
    }
    netRequestConnect(ssid, pass ? pass : "");
    if (pass) memset((void *)pass, 0, strlen(pass));
    cJSON_Delete(o);
    return sendJson(req, "200 OK", "{\"ok\":true,\"message\":\"connecting; check status in a few seconds\"}");
}

esp_err_t hWifiForget(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    netRequestForget();
    return sendJson(req, "200 OK", "{\"ok\":true}");
}

esp_err_t hWifiScan(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    const int n = WiFi.scanNetworks(false, false);
    Json j(3000);
    j.raw("{\"networks\":[");
    for (int i = 0; i < n && i < 20; ++i) {
        j.raw("{");
        j.kstr("ssid", WiFi.SSID(i).c_str());
        j.kint("rssi", WiFi.RSSI(i));
        j.kbool("open", WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
        j.close('}');
        j.raw(",");
    }
    j.close(']');
    j.raw("}");
    WiFi.scanDelete();
    return sendJson(req, "200 OK", j.c_str());
}

esp_err_t hTime(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char *body = readBody(req, 512);
    cJSON *o = body ? cJSON_Parse(body) : nullptr;
    free(body);
    const cJSON *ms = o ? cJSON_GetObjectItemCaseSensitive(o, "epoch_ms") : nullptr;
    bool ok = cJSON_IsNumber(ms) && clockSetEpochMs((int64_t)ms->valuedouble, TimeSource::Phone);
    cJSON_Delete(o);
    if (!ok) return sendErr(req, "400 Bad Request", "bad_time", "epoch_ms missing or out of range");
    Serial.printf("[TIME] set from phone: %lld\n", (long long)clockUnix());
    busPost(Cmd::SettingsChanged);
    return sendJson(req, "200 OK", "{\"ok\":true}");
}

esp_err_t hReboot(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    busPost(Cmd::Reboot);
    return sendJson(req, "200 OK", "{\"ok\":true}");
}

esp_err_t hTimer(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    char action[24];
    if (!queryParam(req, "action", action, sizeof(action)) || !timerActionValid(action))
        return sendErr(req, "400 Bad Request", "bad_action", "unknown timer action");
    if (!busPost(Cmd::TimerCmd, action))
        return sendErr(req, "503 Service Unavailable", "busy", "command queue full");
    return sendJson(req, "202 Accepted", "{\"ok\":true}");
}

esp_err_t hFactoryReset(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    if (!busPost(Cmd::FactoryReset))
        return sendErr(req, "503 Service Unavailable", "busy", "command queue full");
    return sendJson(req, "202 Accepted", "{\"ok\":true,\"message\":\"Restarting to erase settings and apps\"}");
}

esp_err_t hFirmware(httpd_req_t *req) {
    REQUIRE_AUTH(req);
    if (installBusy() || catalogView().busy)
        return sendErr(req, "409 Conflict", "busy", "Wait for the app or catalog operation to finish");
    OtaResult result;
    OtaSession session;
    if (!session.begin(req->content_len, &result))
        return sendErr(req, "400 Bad Request", "firmware", result.msg);
    char buf[2048];
    size_t left = req->content_len;
    while (left) {
        const int n = httpd_req_recv(req, buf, left < sizeof(buf) ? left : sizeof(buf));
        if (n <= 0) {
            session.abort("upload interrupted");
            return sendErr(req, "400 Bad Request", "firmware", "Upload interrupted; previous firmware kept");
        }
        if (!session.write(buf, n)) return sendErr(req, "400 Bad Request", "firmware", result.msg);
        left -= n;
    }
    if (!session.finish()) return sendErr(req, "400 Bad Request", "firmware", result.msg);
    Json j(256);
    j.raw("{");
    j.kbool("ok", true);
    j.kstr("message", result.msg);
    j.close('}');
    const esp_err_t sent = sendJson(req, "200 OK", j.c_str());
    busPost(Cmd::Reboot);
    return sent;
}

struct Route {
    const char *uri;
    httpd_method_t method;
    esp_err_t (*fn)(httpd_req_t *);
};

const Route kRoutes[] = {
    {"/", HTTP_GET, hIndex},
    {"/api/info", HTTP_GET, hInfo},
    {"/api/pair/start", HTTP_POST, hPairStart},
    {"/api/pair", HTTP_POST, hPair},
    {"/api/status", HTTP_GET, hStatus},
    {"/api/apps", HTTP_GET, hApps},
    {"/api/apps/install", HTTP_POST, hInstall},
    {"/api/apps/uninstall", HTTP_POST, hUninstall},
    {"/api/apps/install_builtin", HTTP_POST, hInstallBuiltin},
    {"/api/catalog", HTTP_GET, hCatalog},
    {"/api/catalog/refresh", HTTP_POST, hCatalogRefresh},
    {"/api/catalog/install", HTTP_POST, hCatalogInstall},
    {"/api/apps/launch", HTTP_POST, hLaunch},
    {"/api/apps/errors", HTTP_GET, hErrors},
    {"/api/log", HTTP_GET, hLog},
    {"/api/key", HTTP_POST, hKey},
    {"/api/settings", HTTP_GET, hGetSettings},
    {"/api/settings", HTTP_POST, hPostSettings},
    {"/api/wifi", HTTP_POST, hWifi},
    {"/api/wifi/forget", HTTP_POST, hWifiForget},
    {"/api/wifi/scan", HTTP_GET, hWifiScan},
    {"/api/time", HTTP_POST, hTime},
    {"/api/reboot", HTTP_POST, hReboot},
    {"/api/firmware", HTTP_POST, hFirmware},
    {"/api/timer", HTTP_POST, hTimer},
    {"/api/factory_reset", HTTP_POST, hFactoryReset},
};

}  // namespace

void webRegister(const char *uri, int method, esp_err_t (*fn)(httpd_req_t *));

void webBegin() {
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 40;
    cfg.max_open_sockets = 5;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 10;
    // Priority 1, one below the loop task (2): installs share the CPU with the
    // foreground app instead of starving it (default would be 5). This task
    // runs while loop() yields: 2-5 ms per iteration, or a quarter of the frame
    // after frames longer than 40 ms (R-H-HTTP).
    cfg.task_priority = 1;
    cfg.send_wait_timeout = 10;
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        Serial.println("[WEB] httpd_start failed");
        return;
    }
    for (const Route &r : kRoutes) {
        httpd_uri_t u = {};
        u.uri = r.uri;
        u.method = r.method;
        u.handler = r.fn;
        httpd_register_uri_handler(s_server, &u);
    }
    Serial.println("[WEB] listening on :80");
}

bool webRunning() { return s_server != nullptr; }

void webRegister(const char *uri, int method, esp_err_t (*fn)(httpd_req_t *)) {
    if (!s_server) return;
    httpd_uri_t u = {};
    u.uri = uri;
    u.method = (httpd_method_t)method;
    u.handler = fn;
    httpd_register_uri_handler(s_server, &u);
}

}  // namespace sys
