#include "catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if __has_include(<cJSON.h>)
#include <cJSON.h>
#else
#include "cJSON.h"
#endif

#include "paths.h"
#include "pkg.h"

namespace desk {
namespace {

bool fail(char *err, size_t n, const char *what, const char *id = nullptr) {
    if (err && n) snprintf(err, n, id ? "%s: %s" : "%s", id ? id : what, id ? what : "");
    return false;
}

bool copyStr(const cJSON *o, const char *key, char *dst, size_t cap, bool required, bool ascii) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsString(v)) {
        dst[0] = 0;
        return !required;
    }
    const size_t n = strlen(v->valuestring);
    if (n >= cap || (required && n == 0)) return false;
    for (size_t i = 0; ascii && i < n; ++i)
        if (v->valuestring[i] < 32 || v->valuestring[i] > 126) return false;
    memcpy(dst, v->valuestring, n + 1);
    return true;
}

int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

}  // namespace

bool catalogUrlOk(const char *u) {
    const size_t n = u ? strlen(u) : 0;
    if (n == 0 || n > kCatalogUrlMax || u[0] == '/' || strstr(u, "..") || strstr(u, "://")) return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = u[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                        c == '_' || c == '-' || c == '/';
        if (!ok) return false;
    }
    return true;
}

bool catalogParse(const char *json, size_t len, Catalog *out, char *err, size_t errlen) {
    if (!json || !out) return fail(err, errlen, "no catalog");
    if (len > kCatalogMax) return fail(err, errlen, "catalog larger than 16 KB");
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return fail(err, errlen, "catalog is not valid JSON");
    bool ok = false;
    memset(out, 0, sizeof(*out));
    do {
        const cJSON *fmt = cJSON_GetObjectItemCaseSensitive(root, "format");
        if (!cJSON_IsNumber(fmt) || fmt->valuedouble != 1) { fail(err, errlen, "format must be 1"); break; }
        const cJSON *seq = cJSON_GetObjectItemCaseSensitive(root, "seq");
        if (!cJSON_IsNumber(seq) || seq->valuedouble < 0 || seq->valuedouble > 2147483647.0 ||
            seq->valuedouble != (double)(int64_t)seq->valuedouble) {
            fail(err, errlen, "seq must be a non-negative 31-bit integer");
            break;
        }
        out->seq = (uint32_t)seq->valuedouble;
        if (!copyStr(root, "name", out->name, sizeof(out->name), false, true)) snprintf(out->name, sizeof(out->name), "Catalog");
        const cJSON *apps = cJSON_GetObjectItemCaseSensitive(root, "apps");
        if (!cJSON_IsArray(apps) || cJSON_GetArraySize(apps) > kCatalogAppsMax) {
            fail(err, errlen, "apps must be a list of at most 32 entries");
            break;
        }
        bool bad = false;
        const cJSON *a;
        cJSON_ArrayForEach(a, apps) {
            CatEntry &e = out->apps[out->n];
            if (!cJSON_IsObject(a) || !copyStr(a, "id", e.id, sizeof(e.id), true, true) || !validAppId(e.id)) {
                bad = !fail(err, errlen, "bad id in catalog");
                break;
            }
            for (int i = 0; i < out->n; ++i)
                if (strcmp(out->apps[i].id, e.id) == 0) bad = true;
            if (bad) { fail(err, errlen, "duplicate id", e.id); break; }
            if (!copyStr(a, "version", e.version, sizeof(e.version), true, true) || !parseVersion(e.version, &e.vnum)) {
                bad = !fail(err, errlen, "bad version", e.id);
                break;
            }
            if (!copyStr(a, "name", e.name, sizeof(e.name), true, true) ||
                !copyStr(a, "category", e.category, sizeof(e.category), false, true) ||
                !copyStr(a, "desc", e.desc, sizeof(e.desc), false, true)) {
                bad = !fail(err, errlen, "bad name/category/desc", e.id);
                break;
            }
            if (!e.category[0]) snprintf(e.category, sizeof(e.category), "tool");
            const cJSON *size = cJSON_GetObjectItemCaseSensitive(a, "size");
            const cJSON *api = cJSON_GetObjectItemCaseSensitive(a, "api");
            if (!cJSON_IsNumber(size) || size->valuedouble < 1 || size->valuedouble > kPkgMax || !cJSON_IsNumber(api)) {
                bad = !fail(err, errlen, "bad size/api", e.id);
                break;
            }
            e.size = (uint32_t)size->valuedouble;
            e.api = (int)api->valuedouble;
            char sha[65];
            if (!copyStr(a, "sha256", sha, sizeof(sha), true, true) || strlen(sha) != 64) {
                bad = !fail(err, errlen, "sha256 must be 64 lower-case hex chars", e.id);
                break;
            }
            for (int i = 0; i < 32 && !bad; ++i) {
                const int hi = hexval(sha[2 * i]), lo = hexval(sha[2 * i + 1]);
                if (hi < 0 || lo < 0) bad = true;
                else e.sha[i] = (uint8_t)(hi << 4 | lo);
            }
            if (bad) { fail(err, errlen, "sha256 must be 64 lower-case hex chars", e.id); break; }
            if (!copyStr(a, "url", e.url, sizeof(e.url), true, true) || !catalogUrlOk(e.url)) {
                bad = !fail(err, errlen, "url must be a relative path inside the catalog", e.id);
                break;
            }
            ++out->n;
        }
        ok = !bad;
    } while (false);
    cJSON_Delete(root);
    if (!ok) out->n = 0;
    return ok;
}

bool catalogResolve(const char *catalog_url, const char *rel, char *out, size_t cap) {
    if (!catalog_url || !rel || !catalogUrlOk(rel)) return false;
    const char *slash = strrchr(catalog_url, '/');
    const char *scheme = strstr(catalog_url, "://");
    if (!slash || !scheme || scheme[3] == 0) return false;
    // "http://host" (no path) has its last '/' inside "://": the directory is the whole URL.
    const size_t dir = (slash <= scheme + 2) ? strlen(catalog_url) : (size_t)(slash - catalog_url);
    const int n = snprintf(out, cap, "%.*s/%s", (int)dir, catalog_url, rel);
    return n > 0 && (size_t)n < cap;
}

}  // namespace desk
