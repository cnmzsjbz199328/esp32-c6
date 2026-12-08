#include "pkg.h"

#include <stdio.h>
#include <string.h>

#include "paths.h"
#include "sha256.h"

#if __has_include(<cJSON.h>)
#include <cJSON.h>
#else
#include "cJSON.h"
#endif

namespace desk {

namespace {

bool printable(const char *s, size_t maxlen, bool allow_empty) {
    const size_t n = strlen(s);
    if ((!allow_empty && n == 0) || n > maxlen) return false;
    for (size_t i = 0; i < n; ++i)
        if (s[i] < 32 || s[i] > 126) return false;
    return true;
}

bool copyStr(const cJSON *j, char *out, size_t cap) {
    if (!cJSON_IsString(j) || !j->valuestring) return false;
    const size_t n = strlen(j->valuestring);
    if (n >= cap) return false;
    memcpy(out, j->valuestring, n + 1);
    return true;
}

#define FAIL(...)                              \
    do {                                       \
        snprintf(err, errlen, __VA_ARGS__);    \
        cJSON_Delete(root);                    \
        return false;                          \
    } while (0)

}  // namespace

bool parseVersion(const char *s, uint32_t *vnum) {
    unsigned a = 0, b = 0, c = 0;
    char tail = 0;
    if (!s || strlen(s) > 11) return false;
    if (sscanf(s, "%3u.%3u.%3u%c", &a, &b, &c, &tail) != 3) return false;
    // reject leading '+'/' ' that sscanf would accept
    for (const char *p = s; *p; ++p)
        if (!((*p >= '0' && *p <= '9') || *p == '.')) return false;
    *vnum = a * 1000000u + b * 1000u + c;
    return true;
}

uint32_t parseHeader(const uint8_t *h, char *err, size_t errlen) {
    if (memcmp(h, "MAPK", 4) != 0) {
        snprintf(err, errlen, "not a MAPK package (bad magic)");
        return 0;
    }
    const unsigned fmt = h[4] | (h[5] << 8);
    if (fmt != 1) {
        snprintf(err, errlen, "unsupported package format %u", fmt);
        return 0;
    }
    const uint32_t mlen = (uint32_t)h[8] | (uint32_t)h[9] << 8 | (uint32_t)h[10] << 16 | (uint32_t)h[11] << 24;
    if (mlen == 0 || mlen > kManifestMax) {
        snprintf(err, errlen, "manifest size %u out of range (max %u)", (unsigned)mlen, (unsigned)kManifestMax);
        return 0;
    }
    return mlen;
}

bool parseManifest(const char *json, size_t len, Manifest *m, char *err, size_t errlen) {
    memset(m, 0, sizeof(*m));
    if (len == 0 || len > kManifestMax) {
        snprintf(err, errlen, "manifest size out of range");
        return false;
    }
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root || !cJSON_IsObject(root)) FAIL("manifest is not a JSON object");

    if (!copyStr(cJSON_GetObjectItemCaseSensitive(root, "id"), m->id, sizeof(m->id)) || !validAppId(m->id))
        FAIL("invalid or missing id (expected ^[a-z][a-z0-9_.-]{2,39}$)");
    if (!copyStr(cJSON_GetObjectItemCaseSensitive(root, "name"), m->name, sizeof(m->name)) ||
        !printable(m->name, 16, false))
        FAIL("invalid or missing name (1-16 printable ASCII)");
    if (!copyStr(cJSON_GetObjectItemCaseSensitive(root, "version"), m->version, sizeof(m->version)) ||
        !parseVersion(m->version, &m->vnum))
        FAIL("invalid or missing version (MAJOR.MINOR.PATCH, each 0-999)");

    const cJSON *api = cJSON_GetObjectItemCaseSensitive(root, "api");
    if (!cJSON_IsNumber(api) || api->valuedouble < 1 || api->valuedouble > 1000 ||
        api->valuedouble != (double)api->valueint)
        FAIL("invalid or missing api");
    m->api = api->valueint;

    const cJSON *entry = cJSON_GetObjectItemCaseSensitive(root, "entry");
    if (entry) {
        if (!copyStr(entry, m->entry, sizeof(m->entry))) FAIL("invalid entry");
    } else {
        strcpy(m->entry, "main.lua");
    }
    const size_t el = strlen(m->entry);
    if (!validRelPath(m->entry) || el < 5 || strcmp(m->entry + el - 4, ".lua") != 0)
        FAIL("entry must be a .lua file path");

    const cJSON *cat = cJSON_GetObjectItemCaseSensitive(root, "category");
    if (cat) {
        if (!copyStr(cat, m->category, sizeof(m->category)) ||
            (strcmp(m->category, "game") != 0 && strcmp(m->category, "tool") != 0))
            FAIL("category must be \"game\" or \"tool\"");
    } else {
        strcpy(m->category, "tool");
    }

    const cJSON *caps = cJSON_GetObjectItemCaseSensitive(root, "caps");
    if (caps) {
        if (!cJSON_IsArray(caps)) FAIL("caps must be an array");
        const cJSON *c;
        cJSON_ArrayForEach(c, caps) {
            if (!cJSON_IsString(c)) FAIL("caps entries must be strings");
            if (strcmp(c->valuestring, "led") == 0) m->caps |= kCapLed;
            else FAIL("unsupported capability '%.24s' (API %d)", c->valuestring, kHostApi);
        }
    }

    const cJSON *mem = cJSON_GetObjectItemCaseSensitive(root, "mem_kb");
    m->mem_kb = 64;
    if (mem) {
        if (!cJSON_IsNumber(mem) || mem->valuedouble < 24 || mem->valuedouble > 128) FAIL("mem_kb must be 24-128");
        m->mem_kb = (uint32_t)mem->valuedouble;
    }
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(root, "storage_kb");
    m->storage_kb = 8;
    if (st) {
        if (!cJSON_IsNumber(st) || st->valuedouble < 0 || st->valuedouble > 32) FAIL("storage_kb must be 0-32");
        m->storage_kb = (uint32_t)st->valuedouble;
    }

    const cJSON *col = cJSON_GetObjectItemCaseSensitive(root, "color");
    m->color = 0x4A69;
    if (col) {
        uint8_t rgb[3];
        if (!cJSON_IsString(col) || strlen(col->valuestring) != 7 || col->valuestring[0] != '#' ||
            !fromHex(col->valuestring + 1, rgb, 3))
            FAIL("color must be \"#RRGGBB\"");
        m->color = (uint16_t)(((rgb[0] & 0xF8) << 8) | ((rgb[1] & 0xFC) << 3) | (rgb[2] >> 3));
    }
    const cJSON *desc = cJSON_GetObjectItemCaseSensitive(root, "desc");
    if (desc && (!copyStr(desc, m->desc, sizeof(m->desc)) || !printable(m->desc, 80, true)))
        FAIL("desc must be printable ASCII, max 80");
    const cJSON *author = cJSON_GetObjectItemCaseSensitive(root, "author");
    if (author && (!copyStr(author, m->author, sizeof(m->author)) || !printable(m->author, 32, true)))
        FAIL("author must be printable ASCII, max 32");

    const cJSON *files = cJSON_GetObjectItemCaseSensitive(root, "files");
    if (!cJSON_IsArray(files)) FAIL("missing files array");
    const int nf = cJSON_GetArraySize(files);
    if (nf < 1 || nf > kPkgFilesMax) FAIL("package must contain 1-%d files", kPkgFilesMax);
    bool entry_found = false, icon_found = false;
    const cJSON *icon = cJSON_GetObjectItemCaseSensitive(root, "icon");
    if (icon && (!copyStr(icon, m->icon, sizeof(m->icon)) || !validRelPath(m->icon))) FAIL("invalid icon path");
    uint64_t total = 0;
    const cJSON *f;
    int i = 0;
    cJSON_ArrayForEach(f, files) {
        PkgFile &pf = m->files[i];
        if (!cJSON_IsObject(f)) FAIL("files[%d] is not an object", i);
        if (!copyStr(cJSON_GetObjectItemCaseSensitive(f, "path"), pf.path, sizeof(pf.path)) || !validRelPath(pf.path))
            FAIL("files[%d]: illegal path", i);
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(f, "size");
        if (!cJSON_IsNumber(sz) || sz->valuedouble < 0 || sz->valuedouble > kPkgFileMax ||
            sz->valuedouble != (double)(uint32_t)sz->valuedouble)
            FAIL("files[%d]: size out of range (max %u)", i, (unsigned)kPkgFileMax);
        pf.size = (uint32_t)sz->valuedouble;
        const cJSON *h = cJSON_GetObjectItemCaseSensitive(f, "sha256");
        if (!cJSON_IsString(h) || !fromHex(h->valuestring, pf.sha, 32)) FAIL("files[%d]: bad sha256", i);
        for (int k = 0; k < i; ++k)
            if (strcmp(m->files[k].path, pf.path) == 0) FAIL("duplicate file path '%s'", pf.path);
        // a file and a directory with the same name cannot coexist
        for (int k = 0; k < i; ++k) {
            const size_t a = strlen(m->files[k].path), b = strlen(pf.path);
            const char *lo = a < b ? m->files[k].path : pf.path, *hi = a < b ? pf.path : m->files[k].path;
            const size_t n = a < b ? a : b;
            if (a != b && strncmp(lo, hi, n) == 0 && hi[n] == '/') FAIL("path '%s' conflicts with a directory", lo);
        }
        if (strcmp(pf.path, m->entry) == 0) entry_found = true;
        if (m->icon[0] && strcmp(pf.path, m->icon) == 0) {
            icon_found = true;
            if (pf.size != 8 + 32 * 32 * 2) FAIL("icon must be a 32x32 R565 image");
        }
        total += pf.size;
        ++i;
    }
    m->file_count = nf;
    if (!entry_found) FAIL("entry '%s' is not in files", m->entry);
    if (m->icon[0] && !icon_found) FAIL("icon '%s' is not in files", m->icon);
    if (total + kPkgHeader + len + 32 > kPkgMax) FAIL("package larger than %u bytes", (unsigned)kPkgMax);
    m->payload_bytes = (uint32_t)total;
    cJSON_Delete(root);
    return true;
}

}  // namespace desk
