#include "leds.h"
#include <Arduino.h>
#include <FastLED.h>
#include <string.h>
#include "board.h"
namespace hal {
namespace {
CRGB s_out[DESK_LED_COUNT];
struct Layer {
    desk::Rgb raw[8]; desk::FxSpec base, flash;
    bool active, flashing, has_flash_start;
    uint32_t last_flash_start;
};
Layer s_layers[LED_LAYERS];
uint8_t s_max=96, s_num=1, s_den=1;
uint32_t s_last=0;
bool s_rendered=false, s_debug=false;
LedReading s_read={-1,desk::Fx::Off,{},0,0,0};
}
void ledsBegin() {
    FastLED.addLeds<WS2812B,DESK_LED_PIN,DESK_LED_ORDER>(s_out,DESK_LED_COUNT);
    FastLED.setBrightness(255);
    memset(s_layers,0,sizeof(s_layers));
    s_layers[LED_APP].active=true;
    s_layers[LED_APP].base.fx=desk::Fx::Raw;
    // Initial black frame is sent by ledsShow, with the same accounting as all frames.
}
void ledSet(LedLayer l,int slot,uint8_t r,uint8_t g,uint8_t b) {
    if(l>=LED_LAYERS || slot<0 || slot>=8) return;
    s_layers[l].base.fx=desk::Fx::Raw;
    s_layers[l].raw[slot]={r,g,b};
}
void ledFill(LedLayer l,uint8_t r,uint8_t g,uint8_t b) {
    for(int i=0;i<8;++i) ledSet(l,i,r,g,b);
}
void ledClear(LedLayer l) {
    if(l>=LED_LAYERS) return;
    s_layers[l].base.fx=desk::Fx::Raw;
    memset(s_layers[l].raw,0,sizeof(s_layers[l].raw));
}
void ledReset(LedLayer l) {
    if (l >= LED_LAYERS) return;
    ledClear(l); s_layers[l].flashing = false;
}
void ledActive(LedLayer l,bool on) { if(l<LED_LAYERS) s_layers[l].active=on; }
void ledFx(LedLayer l,const desk::FxSpec &s) {
    if(l>=LED_LAYERS) return;
    s_layers[l].base=s; s_layers[l].active=true;
}
void ledFlash(LedLayer l,const desk::FxSpec &s) {
    if(l>=LED_LAYERS) return;
    auto &v = s_layers[l];
    if (v.has_flash_start && uint32_t(s.start_ms - v.last_flash_start) < 1000) return;
    v.has_flash_start = true; v.last_flash_start = s.start_ms;
    s_layers[l].flash=s; s_layers[l].flash.fx=desk::Fx::Flash;
    s_layers[l].flashing=true; s_layers[l].active=true;
}
void ledBootDone(uint32_t now) {
    // A cleared layer is opaque black (Raw) and would hide SYSTEM/APP until
    // something else reset FEEDBACK, so leave it transparent (Off).
    ledReset(LED_FEEDBACK);
    ledFx(LED_FEEDBACK, {desk::Fx::Off, {}, 0, 0, 0, 0, 0, 0});
    ledFlash(LED_FEEDBACK, {desk::Fx::Flash, desk::kLedSelect, desk::kLvlDim, 0, 0, 0, 1, now});
}
void ledsMax(uint8_t max) { s_max=max; }
void ledsDim(uint8_t num,uint8_t den) { s_den=den ? den : 1; s_num=num; }
void ledsShow(uint32_t now) {
    if(s_rendered && uint32_t(now-s_last)<20) return;
    s_last=now;
    desk::Rgb frame[8]={};
    int top=-1; desk::Fx fx=desk::Fx::Off;
    for(int l=LED_LAYERS-1;l>=0;--l) {
        auto &v=s_layers[l];
        desk::Rgb temp[8];
        // Expire hidden flashes too; they must not replay after an alert ends.
        bool flash=v.flashing && desk::fxRender(v.flash,now,temp);
        v.flashing=flash;
        if(!v.active || top>=0) continue;
        if(flash) { memcpy(frame,temp,sizeof(frame)); fx=desk::Fx::Flash; }
        else if(v.base.fx==desk::Fx::Raw) { memcpy(frame,v.raw,sizeof(frame)); fx=desk::Fx::Raw; }
        else {
            if(!desk::fxRender(v.base,now,frame)) continue;
            fx=v.base.fx;
        }
        top=l;
    }
    // No selected layer must always mean black, including rejected specifications.
    if(top<0) memset(frame,0,sizeof(frame));
    for(auto &c:frame) {
        const uint32_t num=uint32_t(s_max)*(top==LED_ALERT ? 1 : s_num);
        const uint32_t den=255u*(top==LED_ALERT ? 1 : s_den);
        // Settings allow dim_level > brightness. Preserve that ratio, but never
        // wrap a channel or exceed the system's per-channel brightness ceiling.
        auto scaled = [num,den](uint8_t channel) {
            const uint32_t value=channel*num/den;
            return (uint8_t)(value>s_max ? s_max : value);
        };
        c={scaled(c.r),scaled(c.g),scaled(c.b)};
    }
    bool changed=!s_rendered || memcmp(frame,s_read.out,sizeof(frame));
    s_read.top=top; s_read.fx=fx;
    if(changed) {
        memcpy(s_read.out,frame,sizeof(frame));
        for(int i=0;i<8;++i) s_out[DESK_LED_FOR_SLOT(i)]=CRGB(frame[i].r,frame[i].g,frame[i].b);
        const uint32_t begin=micros(); FastLED.show();
        s_read.last_us=micros()-begin;
        if(s_read.last_us>s_read.max_us) s_read.max_us=s_read.last_us;
        ++s_read.count;
    }
    s_rendered=true;
}
LedReading ledsRead() { return s_read; }
void ledDebug(const desk::FxSpec &s) {
    if (s.fx == desk::Fx::Flash) {
        s_debug = true;
        ledFx(LED_FEEDBACK, {desk::Fx::Off, {}, 0, 0, 0, 0, 0, 0});
        ledFlash(LED_FEEDBACK, s);
    } else {
        ledDebugStop(); s_debug=true;
        ledFx(LED_FEEDBACK,s);
    }
}
void ledDebugStop() {
    if(!s_debug) return;
    s_debug=false; s_layers[LED_FEEDBACK].flashing=false;
    s_layers[LED_FEEDBACK].base.fx=desk::Fx::Off;
    ledActive(LED_FEEDBACK,false);
}
}
