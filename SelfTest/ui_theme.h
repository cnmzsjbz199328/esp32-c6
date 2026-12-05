// ui_theme.h -- the ONLY place colours and layout numbers are defined.
// Page and LED code must use these tokens, never colour literals
// (tools/check_ui_theme.py enforces it). Tokens follow
// docs/02_UI_REDESIGN_PLAN.md section 4.1 / 6.1 and the mockup script.
#pragma once
#include <stdint.h>

namespace theme {

constexpr uint16_t rgb565(uint32_t rgb) {
    return (uint16_t)((((rgb >> 16) & 0xF8) << 8) | (((rgb >> 8) & 0xFC) << 3) | ((rgb & 0xFF) >> 3));
}

// 24-bit sources (the LED ring uses these; the LCD uses the 565 versions).
constexpr uint32_t kBg888 = 0x030712;
constexpr uint32_t kPanel888 = 0x0F172A;
constexpr uint32_t kTrack888 = 0x1E293B;
constexpr uint32_t kPrimary888 = 0x38BDF8;
constexpr uint32_t kPositive888 = 0x34D399;
constexpr uint32_t kCaution888 = 0xFBBF24;
constexpr uint32_t kDanger888 = 0xF87171;
constexpr uint32_t kText888 = 0xF8FAFC;
constexpr uint32_t kMuted888 = 0xCBD5E1;
constexpr uint32_t kDim888 = 0x64748B;

constexpr uint16_t kBg = rgb565(kBg888);
constexpr uint16_t kPanel = rgb565(kPanel888);
constexpr uint16_t kTrack = rgb565(kTrack888);
constexpr uint16_t kPrimary = rgb565(kPrimary888);
constexpr uint16_t kPositive = rgb565(kPositive888);
constexpr uint16_t kCaution = rgb565(kCaution888);
constexpr uint16_t kDanger = rgb565(kDanger888);
constexpr uint16_t kText = rgb565(kText888);
constexpr uint16_t kMuted = rgb565(kMuted888);
constexpr uint16_t kDim = rgb565(kDim888);
// Pure test-pattern colours for the LCD card (P2): these must be exact
// primaries, not theme tints, or the edge check would be meaningless.
constexpr uint16_t kPatRed = 0xF800, kPatGreen = 0x07E0, kPatBlue = 0x001F, kPatYellow = 0xFFE0;
constexpr uint16_t kPatWhite = 0xFFFF, kPatBlack = 0x0000, kPatCyan = 0x07FF, kPatMagenta = 0xF81F;

// ---- layout (128x128) --------------------------------------------------------
constexpr int kW = 128, kH = 128;
constexpr int kCx = 64, kCy = 64;
// Status ring: outer radius 62, 4 px wide, the focused segment 6 px wide.
// Each slot spans 45 deg: 38 deg of arc and a 7 deg gap.
constexpr int kRingOuterX2 = 125;   // 62.5 px, in half pixels
constexpr int kRingInnerX2 = 117;   // 58.5 px: inner edge of a 4 px segment
constexpr int kRingFocusX2 = 113;   // 56.5 px: inner edge of the 6 px focus band
constexpr int kSegHalfDeg = 19;
constexpr int kIconRadius = 42;
constexpr int kFocusCircleR = 11;
constexpr int kCenterR = 30;
// Detail card frame.
constexpr int kHeaderH = 16;
constexpr int kBodyTop = 18, kBodyBottom = 116;
constexpr int kDotsY = 123;          // centre line of the page dots
// Frame pacing.
constexpr uint32_t kFrameMs = 33;    // ~30 FPS while animating

// LED ring brightness (0..255 scale applied to the 24-bit tokens).
constexpr uint8_t kLedDim = 18, kLedFocus = 70, kLedRunMax = 90;

}  // namespace theme
