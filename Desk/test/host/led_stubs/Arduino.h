#pragma once
#include <stdint.h>
inline uint32_t fake_us=0;
inline uint32_t micros() { return fake_us; }
