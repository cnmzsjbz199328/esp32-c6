#!/usr/bin/env python3
"""Render E0 design mockups for the SelfTest graphical UI (128x128 ST7735).

These are pixel-level design previews, NOT device captures. Colors are
quantized to RGB565 to match the panel. Text uses Pillow's built-in bitmap
font as a stand-in for the u8g2 fonts the firmware will use. The 1-bit
icon/glyph grids below are meant to be the single source the firmware's
ui_icons.h gets generated from later, so the device and the mockups stay
in sync.

Usage:  python SelfTest/tools/render_ui_mockups.py
Output: SelfTest/docs/ui_mockups/*.png  (4x nearest-neighbour upscale)

        python SelfTest/tools/render_ui_mockups.py --emit-header [path]
        writes the icon/glyph grids as SelfTest/ui_icons.h (default path),
        the firmware's only copy of them. Needs no Pillow.
"""
import math
import sys
from pathlib import Path

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:  # --emit-header works without Pillow
    Image = ImageDraw = ImageFont = None

W = H = 128
SCALE = 4
CX = CY = 64
OUT = Path(__file__).resolve().parent.parent / "docs" / "ui_mockups"


def c565(hex_rgb):
    """Quantize a #RRGGBB token to what an RGB565 panel can actually show."""
    v = int(hex_rgb.lstrip("#"), 16)
    r, g, b = (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF
    return ((r >> 3) << 3 | r >> 5, (g >> 2) << 2 | g >> 6, (b >> 3) << 3 | b >> 5)


# Theme tokens, adapted from esp32-amoled 02_UI_SYSTEM.md section 2.
T = {k: c565(v) for k, v in {
    "bg": "#030712", "panel": "#0F172A", "track": "#1E293B",
    "primary": "#38BDF8", "positive": "#34D399", "caution": "#FBBF24",
    "danger": "#F87171", "text": "#F8FAFC", "muted": "#CBD5E1", "dim": "#64748B",
}.items()}
STATUS_COLOR = {"pass": T["positive"], "warn": T["caution"], "fail": T["danger"],
                "info": T["muted"], "pending": T["track"], "running": T["primary"]}

FONT = None
if ImageFont is not None:
    try:
        FONT = ImageFont.load_default_imagefont()
    except AttributeError:  # Pillow < 10.1
        FONT = ImageFont.load_default()

# ---- 15x15 1-bit icons, ring order = test order = LED order ----------------
ICONS = {
    "lcd": [
        "...............", "...............", "###############", "#.............#",
        "#.............#", "#.............#", "#.............#", "#.............#",
        "#.............#", "#.............#", "###############", "......###......",
        "....#######....", "...............", "...............",
    ],
    "bl": [
        ".......#.......", ".......#.......", "..#....#....#..", "...#.......#...",
        ".....#####.....", "....#.....#....", "....#.....#....", "###.#.....#.###",
        "....#.....#....", "....#.....#....", ".....#####.....", "...#.......#...",
        "..#....#....#..", ".......#.......", ".......#.......",
    ],
    "audio": [
        "...............", "........#......", ".......##...#..", "......#.#....#.",
        "####.#..#..#..#", "#..##...#...#.#", "#...#...#...#.#", "#...#...#...#.#",
        "#...#...#...#.#", "#..##...#...#.#", "####.#..#..#..#", "......#.#....#.",
        ".......##...#..", "........#......", "...............",
    ],
    "btn": [
        "...............", "...............", "...............", ".#############.",
        "#.............#", "#..###...###..#", "#.#####.#####.#", "#.#####.#####.#",
        "#.#####.#####.#", "#..###...###..#", "#.............#", ".#############.",
        "...............", "...............", "...............",
    ],
    "sd": [
        "....#########..", "...#.#.#.#.#.#.", "..#..#.#.#.#.#.", ".#...........#.",
        "#............#.", "#............#.", "#............#.", "#............#.",
        "#............#.", "#............#.", "#............#.", "#............#.",
        "#............#.", "#............#.", "##############.",
    ],
    "wifi": [
        "...............", "...............", "....#######....", "..##.......##..",
        ".#...........#.", "#....#####....#", "...##.....##...", "..#.........#..",
        "......###......", ".....#...#.....", "...............", ".......#.......",
        "......###......", ".......#.......", "...............",
    ],
    "bat": [
        "...............", "...............", "...............", "...............",
        "#############..", "#...........#..", "#.##.##.....###", "#.##.##.....###",
        "#.##.##.....###", "#...........#..", "#############..", "...............",
        "...............", "...............", "...............",
    ],
}


def _led_ring_icon():
    g = [["."] * 15 for _ in range(15)]
    for k in range(8):
        a = math.radians(-90 + 45 * k)
        x, y = round(7 + 6 * math.cos(a)), round(7 + 6 * math.sin(a))
        for dx in (0, 1):
            for dy in (0, 1):
                if 0 <= x + dx - 1 < 15 and 0 <= y + dy - 1 < 15:
                    g[y + dy - 1][x + dx - 1] = "#"
    return ["".join(r) for r in g]


ICONS["led"] = _led_ring_icon()

GLYPHS = {  # 9x8 status glyphs: shape carries the status, not just color
    "pass": ["........#", ".......##", "......##.", "#....##..", "##..##...",
             ".####....", "..##.....", "........."],
    "fail": ["##.....##", ".##...##.", "..##.##..", "...###...", "..##.##..",
             ".##...##.", "##.....##", "........."],
    "warn": ["....#....", "...#.#...", "...#.#...", "..#.#.#..", "..#.#.#..",
             ".#.....#.", ".#..#..#.", "#########"],
    "info": ["....#....", ".........", "...##....", "....#....", "....#....",
             "....#....", "...###...", "........."],
    "pending": ["..#####..", ".#.....#.", "#.......#", "#.......#", "#.......#",
                ".#.....#.", "..#####..", "........."],
}
for grid in list(ICONS.values()) + list(GLYPHS.values()):
    assert len({len(r) for r in grid}) == 1, grid

# Mock results, one per ring slot (order = SelfTest.ino test order).
TESTS = [
    ("lcd", "LCD", "pass", "128x128"),
    ("bl", "Light", "pass", "GPIO6"),
    ("audio", "Audio", "pass", "18 + 40"),
    ("btn", "Keys", "pass", "idle ok"),
    ("sd", "SD", "warn", "0/5 mount"),
    ("wifi", "Wi-Fi", "pass", "7 APs"),
    ("bat", "Batt", "info", "raw 1404"),
    ("led", "LED", "pass", "8 x WS2812"),
]


# ---- drawing helpers -------------------------------------------------------
def new():
    img = Image.new("RGB", (W, H), T["bg"])
    return img, ImageDraw.Draw(img)


def text(img, x, y, s, color, scale=1, align="left"):
    _, _, r, b = FONT.getbbox(s)
    mask = Image.new("L", (max(1, r), max(1, b)), 0)
    ImageDraw.Draw(mask).text((0, 0), s, fill=255, font=FONT)
    if scale > 1:
        mask = mask.resize((mask.width * scale, mask.height * scale), Image.NEAREST)
    if align == "center":
        x -= mask.width // 2
    elif align == "right":
        x -= mask.width
    img.paste(Image.new("RGB", mask.size, color), (x, y), mask)
    return mask.width


def bitmap(d, x, y, grid, color, scale=1):
    for j, row in enumerate(grid):
        for i, ch in enumerate(row):
            if ch == "#":
                d.rectangle([x + i * scale, y + j * scale,
                             x + i * scale + scale - 1, y + j * scale + scale - 1], fill=color)


def bitmap_c(d, cx, cy, grid, color, scale=1):
    bitmap(d, cx - len(grid[0]) * scale // 2, cy - len(grid) * scale // 2, grid, color, scale)


def slot_angle(k):
    return -90 + 45 * k  # slot 0 at 12 o'clock, clockwise


def ring(d, statuses, focus=None, progress=None):
    """8-segment status ring hugging the screen edge (r = 57..62)."""
    for k, st in enumerate(statuses):
        a0, a1 = slot_angle(k) - 19, slot_angle(k) + 19
        width = 6 if k == focus else 4
        r = 62
        box = [CX - r, CY - r, CX + r, CY + r]
        d.arc(box, a0, a1, fill=T["track"], width=width)
        if st == "running" and progress is not None:
            d.arc(box, a0, a0 + (a1 - a0) * progress, fill=T["primary"], width=width)
        elif st != "pending":
            d.arc(box, a0, a1, fill=STATUS_COLOR[st], width=width)


def ring_icons(d, statuses, focus=None, radius=42):
    for k, (icon, _, _, _) in enumerate(TESTS):
        a = math.radians(slot_angle(k))
        x, y = round(CX + radius * math.cos(a)), round(CY + radius * math.sin(a))
        st = statuses[k]
        color = T["dim"] if st in ("pending",) else (T["primary"] if st == "running"
                                                    else STATUS_COLOR[st])
        if k == focus:
            d.ellipse([x - 11, y - 11, x + 11, y + 11], outline=T["primary"])
            color = T["text"]
        bitmap_c(d, x, y, ICONS[icon], color)


def corner_counts(img, d, statuses):
    counts = {s: statuses.count(s) for s in ("pass", "warn", "fail", "info")}
    spots = {"pass": (2, 2, "left"), "warn": (125, 2, "right"),
             "fail": (2, 116, "left"), "info": (125, 116, "right")}
    for st, (x, y, align) in spots.items():
        color = STATUS_COLOR[st] if counts[st] else T["dim"]
        if align == "left":
            bitmap(d, x, y + 1, GLYPHS[st], color)
            text(img, x + 11, y - 1, str(counts[st]), color)
        else:
            w = text(img, x, y - 1, str(counts[st]), color, align="right")
            bitmap(d, x - w - 11, y + 1, GLYPHS[st], color)


def header(img, d, icon, title, status):
    d.rectangle([0, 0, W - 1, 15], fill=T["panel"])
    bitmap(d, 1, 0, ICONS[icon], T["text"])
    text(img, 20, 2, title, T["text"])
    label = status.upper()
    color = STATUS_COLOR[status]
    tw = FONT.getbbox(label)[2]
    x1 = W - 3
    x0 = x1 - tw - 15
    d.rounded_rectangle([x0, 2, x1, 13], radius=5, fill=T["bg"], outline=color)
    bitmap(d, x0 + 3, 4, GLYPHS[status], color)
    text(img, x0 + 13, 2, label, color)


def page_dots(d, current, statuses):
    x0 = CX - (8 * 9) // 2 + 4
    for k, st in enumerate(statuses):
        x = x0 + k * 9
        color = STATUS_COLOR[st] if st != "pending" else T["track"]
        if k == current:
            d.ellipse([x - 3, 120, x + 3, 126], outline=T["text"], fill=color)
        else:
            d.rectangle([x - 1, 122, x, 123], fill=color)  # 2x2: 3px circles alias into '+'


def hint(img, d, x, y, label):
    """Tiny '(+) label' hint -- only for non-discoverable actions."""
    d.ellipse([x, y, x + 8, y + 8], outline=T["dim"])
    d.line([x + 2, y + 4, x + 6, y + 4], fill=T["dim"])
    d.line([x + 4, y + 2, x + 4, y + 6], fill=T["dim"])
    text(img, x + 11, y - 1, label, T["dim"])


ALL = [t[2] for t in TESTS]


# ---- screens -----------------------------------------------------------------
def screen_before():
    """Approximation of the current list UI, for comparison."""
    img, d = new()
    img.paste((0, 0, 0), [0, 0, W, H])  # current sketch uses pure black
    colors = {"pass": (0, 255, 0), "warn": (255, 255, 0), "fail": (255, 0, 0),
              "info": (200, 200, 200)}
    y = 0
    for _, name, st, _ in TESTS:
        label = {"pass": "PASS", "warn": "WARN", "fail": "FAIL", "info": "INFO"}[st]
        text(img, 0, y - 1, f"{label} {name}", colors[st])
        y += 10
    text(img, 0, 117, "6P 1W 0F", (255, 255, 255))
    return img


def screen_scan():
    img, d = new()
    st = ALL[:5] + ["running", "pending", "pending"]
    ring(d, st, focus=5, progress=0.6)
    ring_icons(d, st, radius=42)
    # Center: the test currently running, big.
    d.rectangle([CX - 20, CY - 26, CX + 20, CY + 18], fill=T["bg"])
    bitmap_c(d, CX, CY - 8, ICONS["wifi"], T["primary"], scale=2)
    text(img, CX, CY + 9, "Wi-Fi", T["text"], align="center")
    text(img, 2, 1, "6/8", T["muted"])
    return img


def screen_overview():
    img, d = new()
    ring(d, ALL, focus=5)
    ring_icons(d, ALL, focus=5)
    bitmap_c(d, CX, CY - 13, GLYPHS["pass"], T["positive"], scale=2)
    text(img, CX, CY - 3, "Wi-Fi", T["text"], align="center")
    text(img, CX, CY + 8, "7 APs", T["muted"], align="center")
    corner_counts(img, d, ALL)
    return img


def screen_wifi():
    img, d = new()
    header(img, d, "wifi", "Wi-Fi", "pass")
    text(img, 6, 18, "7", T["text"], scale=3)
    text(img, 26, 37, "APs", T["muted"])
    text(img, 122, 20, "best", T["dim"], align="right")
    text(img, 122, 32, "-48 dBm", T["positive"], align="right")
    rssi = [-48, -55, -61, -67, -72, -80, -88]
    base = 114
    d.line([6, base + 1, 121, base + 1], fill=T["track"])
    y70 = base - round((100 - 70) / 70 * 52)  # -70 dBm reference line
    for x in range(6, 122, 4):
        d.point((x, y70), fill=T["dim"])
    for i, r in enumerate(rssi):
        h = max(2, round((r + 100) / 70 * 52))
        x = 8 + i * 16
        color = T["positive"] if r >= -60 else T["primary"] if r >= -75 else T["dim"]
        d.rectangle([x, base - h, x + 10, base], fill=color)
    page_dots(d, 5, ALL)
    return img


def screen_audio():
    img, d = new()
    header(img, d, "audio", "Audio", "pass")
    # ESP32-C6 node
    d.rounded_rectangle([3, 46, 33, 80], radius=4, fill=T["panel"], outline=T["muted"])
    text(img, 18, 57, "C6", T["text"], align="center")
    text(img, 18, 84, "I2C", T["dim"], align="center")
    # bus trunk + branches
    d.line([34, 63, 44, 63], fill=T["primary"], width=2)
    d.line([44, 36, 44, 93], fill=T["primary"], width=2)
    d.line([44, 36, 55, 36], fill=T["primary"], width=2)
    d.line([44, 92, 55, 92], fill=T["primary"], width=2)
    for y0, name, addr, role in ((22, "ES8311", "0x18", "DAC"), (78, "ES7210", "0x40", "MIC")):
        d.rounded_rectangle([56, y0, 124, y0 + 27], radius=4, fill=T["panel"], outline=T["positive"])
        text(img, 60, y0 + 2, name, T["text"])
        bitmap(d, 113, y0 + 4, GLYPHS["pass"], T["positive"])
        text(img, 60, y0 + 14, f"{addr} {role}", T["muted"])
    # Honest coverage marker: the I2S data path is not exercised.
    d.rectangle([3, 108, 124, 116], fill=T["bg"])
    text(img, 3, 105, "I2S", T["dim"])
    text(img, 124, 105, "NOT TESTED", T["caution"], align="right")
    page_dots(d, 2, ALL)
    return img


def screen_led():
    img, d = new()
    header(img, d, "led", "LED", "pass")
    cy = 62
    # On-screen mirror of the physical ring: here showing "status" mode, so each
    # LED carries its test's result color -- same mapping as the screen ring.
    for k in range(8):
        a = math.radians(slot_angle(k))
        x, y = round(CX + 34 * math.cos(a)), round(cy + 34 * math.sin(a))
        color = STATUS_COLOR[ALL[k]]
        d.ellipse([x - 6, y - 6, x + 6, y + 6], fill=color)
        d.ellipse([x - 6, y - 6, x + 6, y + 6], outline=T["bg"])
    text(img, CX, cy - 10, "status", T["text"], align="center")
    text(img, CX, cy + 1, "1/5", T["dim"], align="center")
    hint(img, d, 38, 106, "mode")
    page_dots(d, 7, ALL)
    return img


def screen_sd():
    img, d = new()
    header(img, d, "sd", "SD", "warn")
    bitmap(d, 6, 22, ICONS["sd"], T["caution"], scale=2)
    text(img, 44, 22, "mount", T["muted"])
    text(img, 44, 34, "0/5", T["caution"], scale=2)
    # Attempt strip: one cell per retry, shape = outcome.
    for i in range(5):
        x = 8 + i * 23
        d.rectangle([x, 62, x + 18, 78], outline=T["caution"])
        bitmap_c(d, x + 9, 70, GLYPHS["fail"], T["caution"])
    # Facts that are already bench-confirmed, so the WARN isn't misread.
    bitmap(d, 8, 88, GLYPHS["pass"], T["positive"])
    text(img, 20, 86, "pins", T["muted"])
    bitmap(d, 66, 88, GLYPHS["pass"], T["positive"])
    text(img, 78, 86, "400k", T["muted"])
    hint(img, d, 38, 103, "retry")
    page_dots(d, 4, ALL)
    return img


SCREENS = [
    ("00_before_list", "Before: list", screen_before),
    ("01_scan", "Scan", screen_scan),
    ("02_overview", "Overview", screen_overview),
    ("03_detail_wifi", "Detail: Wi-Fi", screen_wifi),
    ("04_detail_audio", "Detail: Audio", screen_audio),
    ("05_detail_sd_warn", "Detail: SD (WARN)", screen_sd),
    ("06_detail_led", "Detail: LED", screen_led),
]


GLYPH_ORDER = ["pass", "warn", "fail", "info", "pending"]


def _rows_to_bytes(grid):
    """Arduino_GFX drawBitmap() layout: row-major, MSB first, rows padded to a byte."""
    out = []
    for row in grid:
        bits = [1 if ch == "#" else 0 for ch in row]
        bits += [0] * (-len(bits) % 8)
        for i in range(0, len(bits), 8):
            v = 0
            for b in bits[i:i + 8]:
                v = (v << 1) | b
            out.append(v)
    return out


def emit_header(path):
    slot_icons = [t[0] for t in TESTS]  # ring slot order
    iw, ih = len(ICONS["lcd"][0]), len(ICONS["lcd"])
    gw, gh = len(GLYPHS["pass"][0]), len(GLYPHS["pass"])
    lines = [
        "// ui_icons.h -- GENERATED by tools/render_ui_mockups.py --emit-header.",
        "// Do not edit by hand: change the grids in the script and regenerate, so the",
        "// mockups and the firmware keep using the same pixels.",
        "// Layout: Arduino_GFX drawBitmap() format (row-major, MSB first, byte-padded rows).",
        "#pragma once",
        "#include <stdint.h>",
        "",
        f"#define UI_ICON_W {iw}",
        f"#define UI_ICON_H {ih}",
        f"#define UI_GLYPH_W {gw}",
        f"#define UI_GLYPH_H {gh}",
        "",
        f"// Ring slot order: {', '.join(slot_icons)}",
        f"static const uint8_t kUiIcons[{len(slot_icons)}][{ih * ((iw + 7) // 8)}] = {{",
    ]
    for name in slot_icons:
        data = ", ".join(f"0x{v:02X}" for v in _rows_to_bytes(ICONS[name]))
        lines.append(f"    {{{data}}},  // {name}")
    lines += ["};", "", f"// Glyph order: {', '.join(GLYPH_ORDER)}",
              f"static const uint8_t kUiGlyphs[{len(GLYPH_ORDER)}][{gh * ((gw + 7) // 8)}] = {{"]
    for name in GLYPH_ORDER:
        data = ", ".join(f"0x{v:02X}" for v in _rows_to_bytes(GLYPHS[name]))
        lines.append(f"    {{{data}}},  // {name}")
    lines += ["};", ""]
    Path(path).write_text("\n".join(lines))
    print(f"wrote {path}")


def main():
    if "--emit-header" in sys.argv:
        i = sys.argv.index("--emit-header")
        default = Path(__file__).resolve().parent.parent / "ui_icons.h"
        emit_header(sys.argv[i + 1] if len(sys.argv) > i + 1 else default)
        return
    if Image is None:
        sys.exit("Pillow is required to render mockups (pip install pillow)")
    OUT.mkdir(parents=True, exist_ok=True)
    tiles = []
    for stem, caption, fn in SCREENS:
        img = fn()
        img.resize((W * SCALE, H * SCALE), Image.NEAREST).save(OUT / f"{stem}.png")
        tiles.append((caption, img))

    # Contact sheet: 3x scale, 4 per row, caption above each tile.
    ts, gap, cap = W * 3, 24, 28
    cols = 4
    rows = math.ceil(len(tiles) / cols)
    sheet = Image.new("RGB", (cols * ts + (cols + 1) * gap, rows * (ts + cap) + (rows + 1) * gap),
                      (24, 24, 27))
    for i, (caption, img) in enumerate(tiles):
        x = gap + (i % cols) * (ts + gap)
        y = gap + (i // cols) * (ts + cap + gap)
        text(sheet, x, y, caption, (228, 228, 231), scale=2)
        sheet.paste(img.resize((ts, ts), Image.NEAREST), (x, y + cap))
    sheet.save(OUT / "ui_mockups_sheet.png")
    print(f"wrote {len(tiles)} screens + sheet to {OUT}")


if __name__ == "__main__":
    main()
