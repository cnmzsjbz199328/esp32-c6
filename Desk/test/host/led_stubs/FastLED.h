#pragma once
#include <stdint.h>
#include "Arduino.h"
struct WS2812B {};
enum { RGB };
struct CRGB {
    uint8_t r=0,g=0,b=0;
    CRGB()=default;
    CRGB(uint8_t red,uint8_t green,uint8_t blue):r(red),g(green),b(blue) {}
};
struct FakeFastLED {
    CRGB *out=nullptr;
    unsigned calls=0;
    template<class Chip,int Pin,int Order> void addLeds(CRGB *p,int) { out=p; }
    void setBrightness(int) {}
    void show() { ++calls; fake_us+=250; }
};
inline FakeFastLED FastLED;
