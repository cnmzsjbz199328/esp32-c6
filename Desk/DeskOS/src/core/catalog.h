// Online catalog (format 1): parsing and validation, same rules as
// Desk/tools/catalog.py check_catalog(). Pure C++ + cJSON, host-testable.
// The signature is checked by the caller before parsing (sys/catalog.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace desk {

constexpr size_t kCatalogMax = 16 * 1024;
constexpr int kCatalogAppsMax = 32;
constexpr size_t kCatalogUrlMax = 96;

struct CatEntry {
    char id[41];
    char name[17];
    char version[16];
    char category[8];
    char desc[81];
    char url[kCatalogUrlMax + 1];  // relative to the catalog directory
    uint32_t vnum;
    uint32_t size;
    int api;
    uint8_t sha[32];
};

struct Catalog {
    uint32_t seq;
    char name[41];
    int n;
    CatEntry apps[kCatalogAppsMax];
};

// Relative package path inside the catalog: [A-Za-z0-9._-/], no "..", not absolute.
bool catalogUrlOk(const char *u);
// Parses `json` (len bytes, need not be NUL-terminated). On failure fills err.
bool catalogParse(const char *json, size_t len, Catalog *out, char *err, size_t errlen);
// "<dir of catalog_url>/<rel>" into out; false when it does not fit.
bool catalogResolve(const char *catalog_url, const char *rel, char *out, size_t cap);

}  // namespace desk
