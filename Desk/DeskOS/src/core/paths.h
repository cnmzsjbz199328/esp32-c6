// Path and identifier rules shared by the package installer and the runtime.
// Pure C++, host-testable.
#pragma once

#include <stddef.h>
#include <string.h>

namespace desk {

constexpr size_t kPathMax = 64;
constexpr size_t kSegMax = 32;
constexpr int kPathDepthMax = 2;

inline bool pathSegChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
}

// Relative path inside an app: 1..2 segments of [a-z0-9_.-]{1,32}, no segment
// starting with '.', total length <= 64. Rejects "..", absolute paths,
// backslashes, empty segments and upper case (LittleFS is case-sensitive but
// people's file systems are not).
inline bool validRelPath(const char *p) {
    if (!p) return false;
    const size_t n = strlen(p);
    if (n == 0 || n > kPathMax) return false;
    int depth = 0;
    size_t seg = 0;
    bool seg_start = true;
    for (size_t i = 0; i <= n; ++i) {
        const char c = p[i];
        if (c == '/' || c == '\0') {
            if (seg == 0) return false;  // empty segment, leading or trailing '/'
            if (++depth > kPathDepthMax) return false;
            seg = 0;
            seg_start = true;
            continue;
        }
        if (!pathSegChar(c)) return false;
        if (seg_start && c == '.') return false;  // ".", "..", hidden files
        seg_start = false;
        if (++seg > kSegMax) return false;
    }
    return true;
}

// App id: ^[a-z][a-z0-9_.-]{2,39}$ and no "..".
inline bool validAppId(const char *id) {
    if (!id) return false;
    const size_t n = strlen(id);
    if (n < 3 || n > 40) return false;
    if (!(id[0] >= 'a' && id[0] <= 'z')) return false;
    for (size_t i = 1; i < n; ++i) {
        if (!pathSegChar(id[i])) return false;
        if (id[i] == '.' && id[i - 1] == '.') return false;
    }
    return id[n - 1] != '.';
}

// Store keys: [A-Za-z0-9_.-]{1,32}
inline bool validStoreKey(const char *k, size_t n) {
    if (n == 0 || n > 32) return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = k[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

}  // namespace desk
