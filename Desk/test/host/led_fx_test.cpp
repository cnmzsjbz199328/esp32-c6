// SOURCES: DeskOS/src/core/led_fx.cpp
#include "../../DeskOS/src/core/led_fx.h"
#include "test_util.h"
#include <string.h>
#include <initializer_list>
using namespace desk;
bool black(const Rgb out[8]) { for(int i=0;i<8;++i) if(out[i].r||out[i].g||out[i].b) return false; return true; }
int main() {
    Rgb out[8]; FxSpec s{Fx::Progress,{255,100,20},255,0,0,1000,1,0};
    CHECK(fxRender(s,0,out)); CHECK(black(out));
    s.frac_q15=2048; fxRender(s,0,out); CHECK_EQ(out[0].r,127); CHECK_EQ(out[1].r,0);
    s.frac_q15=16384; fxRender(s,0,out);
    for(int i=0;i<8;++i) CHECK_EQ(out[i].r,i<4 ? 255 : 0);
    s.frac_q15=32768; fxRender(s,0,out); for(auto c:out) CHECK_EQ(c.r,255);
    s.fx=Fx::Busy;
    for(unsigned t: {0u,250u,999u,1000u}) {
        fxRender(s,t,out); unsigned h=t%1000*8/1000;
        CHECK_EQ(out[h].r,255); CHECK_EQ(out[(h+7)%8].r,102); CHECK_EQ(out[(h+6)%8].r,38);
        CHECK_EQ(out[(h+1)%8].r,0);
    }
    s.fx=Fx::Flash;
    for(uint8_t n: {1,3}) {
        s.count=n;
        for(unsigned t=0;t<unsigned(n)*240;++t) {
            CHECK(fxRender(s,t,out)); CHECK_EQ(black(out),t%240>=120);
        }
        CHECK(!fxRender(s,n*240,out)); CHECK(black(out));
    }
    s.fx=Fx::Alert;
    for(unsigned t=0;t<1200;++t) { CHECK(fxRender(s,t,out)); CHECK_EQ(black(out),t%600>=300); }
    s.fx=Fx::Breathe;
    for(uint16_t period: {1,600,2000,10000,65535}) {
        s.period_ms=period;
        unsigned p=period<600 ? 600 : period>10000 ? 10000 : period;
        fxRender(s,p/2,out); CHECK_EQ(out[0].r,255);
        fxRender(s,p,out); CHECK(black(out));
        for(unsigned t=0;t<p;++t) { fxRender(s,t,out); CHECK(out[0].g<=100); CHECK(out[0].b<=20); }
    }
    s.level=0;
    for(Fx f: {Fx::Marker,Fx::Progress,Fx::Busy,Fx::Flash,Fx::Alert,Fx::Breathe}) {
        s.fx=f; fxRender(s,42,out); CHECK(black(out));
    }
    s.fx=Fx::Marker; s.slot=8; CHECK(!fxRender(s,0,out)); CHECK(black(out));
    s.slot=7; s.level=70; CHECK(fxRender(s,0,out)); CHECK_EQ(out[7].r,70);
    s.fx=Fx::Busy; s.period_ms=1000; s.start_ms=0xffffff00u;
    fxRender(s,0x10,out); CHECK_EQ(out[2].r,70);
    CHECK(!strcmp(fxName(Fx::Progress),"progress"));
    return test_report("led_fx");
}
