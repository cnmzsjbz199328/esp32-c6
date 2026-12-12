// LCD, canvas and backlight. Only the loop task may call these.
#pragma once

#include <Arduino.h>
#include <Arduino_GFX_Library.h>

namespace hal {

bool displayBegin();
Arduino_GFX *gfx();            // drawing target: the 32 KB canvas (or the panel if allocation failed)
bool hasCanvas();
void displaySleep(bool asleep);
void flush();                  // push the canvas to the panel
uint32_t lastFlushUs();
void backlight(int percent);   // 0..100
int backlightPercent();
void screenshot(Print &out);   // "[SHOT] 128 128 RGB565LE 32768" + raw + "[SHOT] END"

}  // namespace hal
