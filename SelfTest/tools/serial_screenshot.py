#!/usr/bin/env python3
"""Grab the SelfTest canvas over serial and save it as a PNG (no Pillow needed).

Optionally sends UI commands first (e.g. "e" to open the focused card), so a
page can be captured without touching the board:

    python SelfTest/tools/serial_screenshot.py /dev/cu.usbmodem21201 out.png [--keys e] [--scale 4]

Protocol (ui_render.cpp): the board answers "s" with
"[SHOT] 128 128 RGB565LE 32768\\n", 32768 raw bytes, then "\\n[SHOT] END\\n".
Opens the port without resetting the chip (DTR=1, RTS=0 first; see
serial_capture.py) and always gives up after --timeout seconds.
"""
import argparse
import os
import signal
import struct
import sys
import time
import zlib

import serial


def open_port(port):
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.1
    s.write_timeout = 1.0
    s.dtr = True
    s.rts = False
    s.open()
    s.dtr = False
    return s


def read_until(s, marker, deadline):
    buf = b""
    while time.time() < deadline:
        buf += s.read(4096)
        i = buf.find(marker)
        if i >= 0:
            return buf[:i], buf[i + len(marker):]
    raise TimeoutError(f"timed out waiting for {marker!r}")


def png_bytes(w, h, rgb_rows):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + bytes(row) for row in rgb_rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("out")
    ap.add_argument("--keys", default="", help="commands to send first, e.g. 'nne'")
    ap.add_argument("--settle", type=float, default=0.6, help="seconds to wait after the keys")
    ap.add_argument("--scale", type=int, default=4, help="nearest-neighbour upscale")
    ap.add_argument("--timeout", type=float, default=10.0)
    a = ap.parse_args()

    # Hard bound on the whole run, including a close() that waits on unsent
    # output (see serial_capture.py hard_deadline).
    signal.signal(signal.SIGALRM, lambda *_: (sys.stderr.write("[serial_screenshot] hard deadline hit\n"), os._exit(3)))
    signal.alarm(int(a.timeout + len(a.keys) * 0.35 + a.settle) + 5)
    s = open_port(a.port)
    deadline = time.time() + a.timeout
    try:
        for ch in a.keys:
            s.write(ch.encode())
            time.sleep(0.35)  # one 220 ms focus animation per key
        time.sleep(a.settle)
        s.reset_input_buffer()
        s.write(b"s")
        _, rest = read_until(s, b"[SHOT] ", deadline)
        header, rest = (rest.split(b"\n", 1) + [b""])[:2] if b"\n" in rest else (rest + s.readline(), b"")
        w, h, fmt, n = header.split()[:4]
        w, h, n = int(w), int(h), int(n)
        if fmt != b"RGB565LE":
            sys.exit(f"unexpected format {fmt!r}")
        data = rest
        while len(data) < n and time.time() < deadline:
            data += s.read(n - len(data))
        if len(data) < n:
            sys.exit(f"short frame: {len(data)}/{n} bytes")
        data = data[:n]
    finally:
        try:
            s.reset_output_buffer()  # nothing left for close() to drain
        except Exception:
            pass
        s.close()

    rows = []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            v = data[2 * (y * w + x)] | (data[2 * (y * w + x) + 1] << 8)
            r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
            px = bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
            row += px * a.scale
        rows.extend([row] * a.scale)
    with open(a.out, "wb") as f:
        f.write(png_bytes(w * a.scale, h * a.scale, rows))
    print(f"saved {a.out} ({w}x{h} x{a.scale})")


if __name__ == "__main__":
    main()
