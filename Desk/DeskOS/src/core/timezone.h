// Validated POSIX TZ subset used by the settings page, with explicit DST rules.
#pragma once
#include <stddef.h>
namespace desk {
namespace tz_detail {
inline bool alpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
inline bool digit(char c) { return c >= '0' && c <= '9'; }
inline bool number(const char *&p, unsigned lo, unsigned hi) {
    if (!digit(*p)) return false;
    unsigned n = 0;
    while (digit(*p)) { n = n * 10 + (*p++ - '0'); if (n > hi) return false; }
    return n >= lo;
}
inline bool name(const char *&p) {
    unsigned n = 0;
    if (*p == '<') {
        ++p;
        while (alpha(*p) || digit(*p) || *p == '+' || *p == '-') { ++p; ++n; }
        if (*p++ != '>') return false;
    } else while (alpha(*p)) { ++p; ++n; }
    return n >= 3;
}
inline bool offset(const char *&p, unsigned hours) {
    if (*p == '+' || *p == '-') ++p;
    if (!number(p, 0, hours)) return false;
    if (*p == ':') { ++p; if (!number(p, 0, 59)) return false;
        if (*p == ':') { ++p; if (!number(p, 0, 59)) return false; }
    }
    return true;
}
inline bool rule(const char *&p) {
    if (*p == 'M') {
        ++p; if (!number(p, 1, 12) || *p++ != '.') return false;
        if (!number(p, 1, 5) || *p++ != '.') return false;
        if (!number(p, 0, 6)) return false;
    } else if (*p == 'J') { ++p; if (!number(p, 1, 365)) return false; }
    else if (!number(p, 0, 365)) return false;
    if (*p == '/') { ++p; if (!offset(p, 167)) return false; }
    return true;
}
}
inline bool validPosixTz(const char *p) {
    if (!p) return false;
    size_t len = 0;
    while (p[len]) { if (++len >= 64) return false; }
    using namespace tz_detail;
    if (!name(p) || !offset(p, 24)) return false;
    if (!*p) return true;
    if (!name(p)) return false;
    if (*p != ',' && !offset(p, 24)) return false;
    // Requiring both rules avoids libc-specific default DST calendars.
    if (*p++ != ',' || !rule(p) || *p++ != ',' || !rule(p)) return false;
    return *p == 0;
}
}  // namespace desk
