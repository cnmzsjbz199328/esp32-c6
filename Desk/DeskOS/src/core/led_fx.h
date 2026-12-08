#pragma once
#include <stdint.h>
namespace desk {
struct Rgb { uint8_t r, g, b; };
constexpr Rgb kLedSelect{20,80,255}, kLedAccent{255,140,0}, kLedOk{0,255,60},
    kLedBad{255,0,0}, kLedAlert{255,72,0};
constexpr uint8_t kLvlDim=18, kLvlFocus=70, kLvlMax=90;
enum class Fx : uint8_t { Off, Raw, Marker, Progress, Busy, Flash, Alert, Breathe };
struct FxSpec {
    Fx fx; Rgb color; uint8_t level; uint8_t slot; uint16_t frac_q15;
    uint16_t period_ms; uint8_t count; uint32_t start_ms;
};
bool fxRender(const FxSpec &s, uint32_t now_ms, Rgb out[8]);
const char *fxName(Fx fx);
}
