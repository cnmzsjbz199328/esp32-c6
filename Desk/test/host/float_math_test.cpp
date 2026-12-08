#include "../../DeskOS/src/core/float_math.h"
#include "test_util.h"
#include <float.h>
#include <string.h>
#include <algorithm>

static uint32_t ordered(float x) {
    uint32_t bits;
    memcpy(&bits, &x, 4);
    return (bits & 0x80000000u) ? ~bits : bits | 0x80000000u;
}
static uint32_t worst = 0;
static void compare(float x) {
    const float actual[] = {desk_sinf(x), desk_cosf(x)};
    const float reference[] = {(float)sin((double)x), (float)cos((double)x)};
    for (int i = 0; i < 2; ++i) {
        if (isnan(reference[i])) { CHECK(isnan(actual[i])); continue; }
        const uint32_t a = ordered(actual[i]), b = ordered(reference[i]);
        const uint32_t distance = a > b ? a - b : b - a;
        worst = std::max(worst, distance);
        CHECK_MSG(distance <= 2, "trig error exceeds two binary32 ULPs");
    }
}
int main() {
    uint32_t rng = 0x58e9b16u;
    for (int i = 0; i < 1000000; ++i) {
        rng = rng * 1664525u + 1013904223u;
        compare((float)((double)(int32_t)rng / 2048.0));
    }
    for (int n = -667544; n <= 667544; n += 17) {
        const float x = (float)((double)n * 1.57079632679489661923);
        compare(x);
        compare(nextafterf(x, INFINITY));
        compare(nextafterf(x, -INFINITY));
    }
    for (float x : {0.0f, -0.0f, 128.0f, -128.0f, 1048576.0f, -1048576.0f,
                    nextafterf(1048576.0f, INFINITY), FLT_MIN, FLT_MAX, INFINITY, -INFINITY, NAN}) compare(x);
    CHECK(signbit(desk_sinf(-0.0f)));
    CHECK_EQ(desk_cosf(0.0f), 1);
    printf("float_math_test: worst error %u ULP\n", worst);
    return test_report("float_math_test");
}
