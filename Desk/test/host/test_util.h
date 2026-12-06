// Minimal assertion helpers for the host tests.
#pragma once

#include <stdio.h>

static int g_checks = 0;
static int g_failed = 0;

#define CHECK_MSG(cond, msg)                                                              \
    do {                                                                                  \
        ++g_checks;                                                                       \
        if (!(cond)) {                                                                    \
            ++g_failed;                                                                   \
            fprintf(stderr, "FAIL %s:%d: %s  [%s]\n", __FILE__, __LINE__, #cond, (msg)); \
        }                                                                                 \
    } while (0)

#define CHECK(cond) CHECK_MSG(cond, "")

#define CHECK_EQ(a, b)                                                                     \
    do {                                                                                   \
        ++g_checks;                                                                        \
        const long long _a = (long long)(a), _b = (long long)(b);                          \
        if (_a != _b) {                                                                    \
            ++g_failed;                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, \
                    #b, _a, _b);                                                           \
        }                                                                                  \
    } while (0)

static inline int test_report(const char *name) {
    printf("%s: %d checks, %d failed\n", name, g_checks, g_failed);
    return g_failed ? 1 : 0;
}
