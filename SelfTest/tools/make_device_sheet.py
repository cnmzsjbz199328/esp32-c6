#!/usr/bin/env python3
"""Contact sheet of real device screenshots (docs/ui_device/*.png -> ui_device_sheet.png).

The screenshots come from the board's canvas via tools/serial_screenshot.py,
so unlike docs/ui_mockups/ (E0 renders) they show what the firmware drew.
Usage: python3 SelfTest/tools/make_device_sheet.py   (needs Pillow)
"""
import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

DIR = Path(__file__).resolve().parent.parent / "docs" / "ui_device"
# (file stem, caption) in reading order; missing files are skipped.
ORDER = [
    ("scan", "Scan"), ("overview", "Overview"),
    ("card_0_lcd", "LCD: edges+bars"), ("card_0_lcd_grey", "LCD: grey ramp"),
    ("card_1_light", "Light"), ("card_2_audio", "Audio"), ("card_3_keys", "Keys"),
    ("card_4_sd", "SD"), ("card_5_wifi", "Wi-Fi"), ("card_6_batt", "Batt"),
    ("card_7_led", "LED: status"), ("card_7_led_chase", "LED: chase"),
]


def main():
    tiles = [(cap, Image.open(DIR / f"{stem}.png").convert("RGB")) for stem, cap in ORDER
             if (DIR / f"{stem}.png").exists()]
    if not tiles:
        raise SystemExit(f"no screenshots in {DIR}")
    ts, gap, cap_h, cols = 384, 24, 28, 4
    rows = math.ceil(len(tiles) / cols)
    sheet = Image.new("RGB", (cols * ts + (cols + 1) * gap, rows * (ts + cap_h) + (rows + 1) * gap), (24, 24, 27))
    d = ImageDraw.Draw(sheet)
    try:
        font = ImageFont.load_default(size=20)
    except TypeError:  # Pillow < 10.1
        font = ImageFont.load_default()
    for i, (cap, img) in enumerate(tiles):
        x = gap + (i % cols) * (ts + gap)
        y = gap + (i // cols) * (ts + cap_h + gap)
        d.text((x, y), cap, fill=(228, 228, 231), font=font)
        sheet.paste(img.resize((ts, ts), Image.NEAREST), (x, y + cap_h))
    out = DIR / "ui_device_sheet.png"
    sheet.save(out)
    print(f"wrote {out} ({len(tiles)} screens)")


if __name__ == "__main__":
    main()
