#!/usr/bin/env python3
"""Fail if UI/LED code uses colour literals instead of ui_theme.h tokens.

docs/02_UI_REDESIGN_PLAN.md section 4.1: colours are defined once, in
ui_theme.h; page code must not contain RGB565_* names or 0xRRGGBB-style
literals. Run from anywhere; exit code 1 lists the offending lines.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent  # SelfTest/
CHECKED = ["ui_render.cpp", "ui_render.h", "led_mirror.cpp", "led_mirror.h", "SelfTest.ino", "hw_tests.cpp"]
PATTERNS = [
    (re.compile(r"\bRGB565_[A-Z_]+\b"), "Arduino_GFX colour constant"),
    (re.compile(r"\bCRGB::[A-Za-z]+\b"), "FastLED named colour"),
    # CRGB(0, 0, 0) means "off" and is allowed; any other literal triple is a colour.
    (re.compile(r"\bCRGB\(\s*(?!0\s*,\s*0\s*,\s*0\s*\))\d+\s*,\s*\d+\s*,\s*\d+\s*\)"), "FastLED literal colour"),
    (re.compile(r"\b0x[0-9A-Fa-f]{4}\b(?!\s*[,}]\s*//\s*icon)"), "16-bit colour literal"),
    (re.compile(r"\b0x[0-9A-Fa-f]{6}\b"), "24-bit colour literal"),
]

bad = []
for name in CHECKED:
    path = ROOT / name
    if not path.exists():
        continue
    for i, line in enumerate(path.read_text().splitlines(), 1):
        code = line.split("//", 1)[0]
        for rx, what in PATTERNS:
            if rx.search(code):
                bad.append(f"{name}:{i}: {what}: {line.strip()}")
if bad:
    print("colour literals outside ui_theme.h:")
    print("\n".join(bad))
    sys.exit(1)
print(f"theme check: {len(CHECKED)} files clean")
