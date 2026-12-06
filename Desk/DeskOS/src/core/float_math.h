// Bounded Cody-Waite argument reduction for binary32 sin/cos on soft-float CPUs.
// Pi/2 split constants: fdlibm e_rem_pio2.c (netlib.org/fdlibm).
// The 33-bit high part times a <=20-bit integer is exact in binary64.
// Outside this proven range, retain the platform libm implementation.
#pragma once
#include <math.h>
#include <stdint.h>

static inline float desk_trigf(float x, int cosine) {
    const float magnitude = fabsf(x);
    if (!(magnitude >= 128.0f && magnitude <= 1048576.0f))
        return cosine ? cosf(x) : sinf(x);
    const double value = (double)x;
    const int32_t n = (int32_t)(value * 0.63661977236758134308 + (x < 0 ? -0.5 : 0.5));
    const double high = value - (double)n * 1.57079632673412561417;
    const float r = (float)(high - (double)n * 6.07710050650619224932e-11);
    const unsigned quadrant = ((uint32_t)n + (cosine ? 1u : 0u)) & 3u;
    const float result = (quadrant & 1u) ? cosf(r) : sinf(r);
    return (quadrant & 2u) ? -result : result;
}
static inline float desk_sinf(float x) { return desk_trigf(x, 0); }
static inline float desk_cosf(float x) { return desk_trigf(x, 1); }
