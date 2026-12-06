#pragma once

#include <stdint.h>
#include <Arduino_GFX_Library.h>

namespace arcade {

void begin(Arduino_GFX *target, Arduino_Canvas *canvas);
void input(bool plus_down, bool plus_pressed, bool boot_pressed, bool boot_long, uint32_t now_ms);
void tick(uint32_t now_ms);
void render();

}  // namespace arcade
