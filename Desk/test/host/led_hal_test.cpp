// SOURCES: DeskOS/src/core/led_fx.cpp DeskOS/src/hal/leds.cpp -Itest/host/led_stubs
#include "../../DeskOS/src/hal/leds.h"
#include "led_stubs/FastLED.h"
#include "test_util.h"
using namespace hal;
using namespace desk;
int main() {
    ledsBegin(); ledsMax(255); ledFill(LED_APP,255,100,20); ledsShow(0);
    CHECK_EQ(ledsRead().top,LED_APP); CHECK_EQ(FastLED.calls,1);
    ledSet(LED_APP,0,123,0,0); ledsShow(19); CHECK_EQ(FastLED.calls,1);
    ledsShow(20); CHECK_EQ(FastLED.calls,2); CHECK_EQ(FastLED.out[2].r,123);
    for(uint32_t t=40;t<100;t+=20) ledsShow(t);
    CHECK_EQ(FastLED.calls,2);
    FxSpec marker{Fx::Marker,kLedSelect,kLvlFocus,3,0,0,0,100};
    ledFx(LED_SYSTEM,marker); ledsShow(100);
    CHECK_EQ(ledsRead().top,LED_SYSTEM); CHECK_EQ(ledsRead().out[3].b,70);
    FxSpec flash{Fx::Flash,kLedOk,kLvlMax,0,0,0,1,120};
    ledFlash(LED_SYSTEM,flash); ledsShow(120);
    CHECK_EQ(ledsRead().fx,Fx::Flash); CHECK_EQ(ledsRead().out[0].g,90);
    ledsShow(240); CHECK_EQ(ledsRead().out[0].g,0); CHECK_EQ(ledsRead().top,LED_SYSTEM);
    ledsShow(360); CHECK_EQ(ledsRead().fx,Fx::Marker); CHECK_EQ(ledsRead().out[3].b,70);
    ledSet(LED_SYSTEM,5,11,22,33); ledsShow(380);
    CHECK_EQ(ledsRead().fx,Fx::Raw); CHECK_EQ(ledsRead().out[3].b,0); CHECK_EQ(ledsRead().out[5].b,33);
    ledFx(LED_FEEDBACK,{Fx::Off,{0,0,0},0,0,0,0,0,0});
    flash.start_ms=400; ledFlash(LED_FEEDBACK,flash); ledsShow(400);
    CHECK_EQ(ledsRead().top,LED_FEEDBACK);
    ledFx(LED_ALERT,{Fx::Alert,kLedAlert,kLvlMax,0,0,0,0,420});
    ledsDim(1,4); ledsShow(420); CHECK_EQ(ledsRead().top,LED_ALERT); CHECK_EQ(ledsRead().out[0].r,90);
    ledsShow(800); ledActive(LED_ALERT,false); ledsShow(820);
    CHECK_EQ(ledsRead().top,LED_SYSTEM); // hidden feedback flash expired
    CHECK_EQ(ledsRead().out[5].b,8);
    ledActive(LED_SYSTEM,false); ledsShow(840); CHECK_EQ(ledsRead().top,LED_APP);
    CHECK_EQ(ledsRead().out[0].r,30); // APP also dims
    ledsMax(128); ledsShow(860); CHECK_EQ(ledsRead().out[0].r,15);
    ledFx(LED_FEEDBACK,marker); ledsShow(880); CHECK_EQ(ledsRead().top,LED_FEEDBACK);
    CHECK_EQ(ledsRead().out[3].b,8); // FEEDBACK dims and receives brightness cap
    ledActive(LED_FEEDBACK,false); ledActive(LED_APP,false); ledsShow(900); CHECK_EQ(ledsRead().top,-1);
    CHECK_EQ(ledsRead().out[0].r,0);
    CHECK_EQ(ledsRead().last_us,250); CHECK_EQ(ledsRead().max_us,250); CHECK_EQ(ledsRead().count,FastLED.calls);
    ledActive(LED_APP,true); ledsDim(2,1); ledsShow(920);
    CHECK_EQ(ledsRead().out[0].r,123); CHECK_EQ(ledsRead().out[1].r,128);
    ledsDim(2,0); ledsShow(940); CHECK_EQ(ledsRead().out[0].r,123);
    ledsDim(0,1); ledsShow(960); CHECK_EQ(ledsRead().out[1].r,0);
    ledFx(LED_SYSTEM,{Fx::Off,{},0,0,0,0,0,0}); ledsMax(255); ledsDim(1,1);
    flash.start_ms=2000; ledFlash(LED_SYSTEM,flash); ledsShow(2000);
    CHECK_EQ(ledsRead().out[0].g,90);
    flash.start_ms=2050; flash.color=kLedBad; ledFlash(LED_SYSTEM,flash); ledsShow(2060);
    CHECK_EQ(ledsRead().out[0].g,90); // request dropped, original group unchanged
    ledsShow(2240); CHECK_EQ(ledsRead().top,LED_APP);
    flash.start_ms=2999; ledFlash(LED_SYSTEM,flash); ledsShow(3000); CHECK_EQ(ledsRead().top,LED_APP);
    flash.start_ms=3000; ledFlash(LED_SYSTEM,flash); ledsShow(3020); CHECK_EQ(ledsRead().out[0].r,90);
    flash.start_ms=0xfffffff0u; flash.color=kLedOk; ledFlash(LED_SYSTEM,flash); ledsShow(0xfffffff0u);
    flash.start_ms=0x20u; flash.color=kLedBad; ledFlash(LED_SYSTEM,flash); ledsShow(0x20u);
    CHECK_EQ(ledsRead().out[0].g,90);
    flash.start_ms=0x3d8u; ledFlash(LED_SYSTEM,flash); ledsShow(0x3d8u); CHECK_EQ(ledsRead().out[0].r,90);
    ledReset(LED_SYSTEM); ledsShow(0x3ecu);
    CHECK_EQ(ledsRead().fx,Fx::Raw); CHECK_EQ(ledsRead().out[0].r,0);
    flash.start_ms=0x3f0u; ledFlash(LED_SYSTEM,flash); ledsShow(0x408u);
    CHECK_EQ(ledsRead().fx,Fx::Raw); // owner reset cancels output, keeps layer cooldown
    // Boot end (2026-12-12): the boot ring must not leave FEEDBACK opaque
    // black, or the SYSTEM marker stays dark until the first B long press.
    ledsBegin(); ledsMax(255); ledsDim(1,1);
    ledFx(LED_FEEDBACK,{Fx::Progress,kLedSelect,kLvlDim,0,32768,0,0,0}); ledsShow(0x2000u);
    CHECK_EQ(ledsRead().top,LED_FEEDBACK);
    ledActive(LED_APP,false); ledFx(LED_SYSTEM,marker);
    ledBootDone(0x2100u); ledsShow(0x2100u); CHECK_EQ(ledsRead().fx,Fx::Flash);
    ledsShow(0x2600u); CHECK_EQ(ledsRead().top,LED_SYSTEM); CHECK_EQ(ledsRead().fx,Fx::Marker);
    CHECK_EQ(ledsRead().out[3].b,70);
    return test_report("led_hal");
}
