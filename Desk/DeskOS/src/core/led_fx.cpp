#include "led_fx.h"
#include <string.h>
namespace desk {
namespace {
Rgb scale(Rgb c, uint32_t n, uint32_t d) {
    return {(uint8_t)(c.r*n/d), (uint8_t)(c.g*n/d), (uint8_t)(c.b*n/d)};
}
}
const char *fxName(Fx fx) {
    switch(fx) {
        case Fx::Off: return "off"; case Fx::Raw: return "raw";
        case Fx::Marker: return "marker"; case Fx::Progress: return "progress";
        case Fx::Busy: return "busy"; case Fx::Flash: return "flash";
        case Fx::Alert: return "alert"; case Fx::Breathe: return "breathe";
    }
    return "invalid";
}
bool fxRender(const FxSpec &s, uint32_t now, Rgb out[8]) {
    memset(out, 0, sizeof(Rgb)*8);
    const Rgb c=scale(s.color,s.level,255);
    const uint32_t elapsed=now-s.start_ms;
    switch(s.fx) {
        case Fx::Off: return false;
        case Fx::Raw: return true; // Raw is rendered by the driver, not this function.
        case Fx::Marker:
            if(s.slot>=8) return false;
            out[s.slot]=c; return true;
        case Fx::Progress: {
            const uint32_t q=s.frac_q15>32768 ? 32768 : s.frac_q15;
            const uint32_t n=q*8;
            for(unsigned i=0;i<8;++i)
                out[i]= n>=(i+1)*32768 ? c : n>i*32768 ? scale(c,n-i*32768,32768) : Rgb{};
            return true;
        }
        case Fx::Busy: {
            const uint32_t period=s.period_ms ? s.period_ms : 1000;
            unsigned head=(elapsed%period)*8/period;
            out[head]=c; out[(head+7)%8]=scale(c,40,100); out[(head+6)%8]=scale(c,15,100);
            return true;
        }
        case Fx::Flash: {
            const unsigned count=s.count<1 ? 1 : s.count>3 ? 3 : s.count;
            if(elapsed>=count*240) return false;
            if(elapsed%240>=120) return true;
            break;
        }
        case Fx::Alert:
            if(elapsed%600>=300) return true;
            break;
        case Fx::Breathe: {
            uint32_t period=s.period_ms ? s.period_ms : 2000;
            if(period<600) period=600;
            if(period>10000) period=10000;
            const uint32_t p=elapsed%period;
            const uint32_t wave=p<=period/2 ? p*2 : (period-p)*2;
            for(unsigned i=0;i<8;++i) out[i]=scale(c,wave,period);
            return true;
        }
        default: return false;
    }
    for(unsigned i=0;i<8;++i) out[i]=c;
    return true;
}
}
