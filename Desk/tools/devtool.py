#!/usr/bin/env python3
"""Bench helper for DeskOS over the USB serial port (physical access only).

    devtool.py wifi --ssid NAME --keychain   give the board this Mac's Wi-Fi
                                             (password read from the macOS keychain,
                                             sent straight to the board, never printed)
    devtool.py token                         register a test API token (only its
                                             SHA-256 goes over serial); saved to
                                             build/desk_token (gitignored, mode 600)
    devtool.py ip                            print the board's station IP (asks over serial)

Every serial session is time-limited. The port is opened with DTR=1/RTS=0 first
so opening it does not reset the chip (see SelfTest/tools/serial_capture.py).
"""
import argparse
import getpass
import hashlib
import os
import re
import secrets
import subprocess
import sys
import time

import serial

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOKEN_FILE = os.path.join(ROOT, "build", "desk_token")


def default_port():
    ports = sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))
    if not ports:
        sys.exit("no /dev/cu.usbmodem* port")
    return "/dev/" + ports[0]


def open_port(port):
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.05
    s.write_timeout = 1.0
    s.dtr = True
    s.rts = False
    s.open()
    s.dtr = False
    return s


def session(port, line, until, seconds, show=re.compile(r".*")):
    """Send one console line, print matching output lines until `until` matches."""
    s = open_port(port)
    try:
        s.reset_input_buffer()
        s.write(line.encode() + b"\n")
        s.flush()
        buf, end, hit = b"", time.time() + seconds, None
        while time.time() < end:
            buf += s.read(512)
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                text = raw.decode("utf-8", "replace").rstrip()
                if show.search(text):
                    print(text)
                m = until.search(text)
                if m:
                    hit = m
                    end = 0
                    break
        return hit
    finally:
        try:
            s.reset_output_buffer()
        except Exception:
            pass
        s.close()


def cmd_wifi(a):
    if a.keychain:
        r = subprocess.run(["security", "find-generic-password", "-D", "AirPort network password", "-a", a.ssid, "-w"],
                           capture_output=True, text=True, timeout=120)
        if r.returncode != 0:
            sys.exit("keychain lookup failed (denied or no saved password for that network)")
        pw = r.stdout.rstrip("\n")
    elif sys.stdin.isatty():
        pw = getpass.getpass("Wi-Fi password for %s (not shown): " % a.ssid)
    else:
        pw = sys.stdin.readline().rstrip("\n")
    line = ":wifi %s %s" % (a.ssid.encode().hex(), pw.encode().hex())
    pw = None
    hit = session(a.port, line, re.compile(r"\[NET\] (connected, ip (\S+)|failed: .*)"), 40,
                  show=re.compile(r"^\[NET\]"))
    line = None
    if not hit:
        sys.exit("no [NET] result within 40 s")
    return 0 if "connected" in hit.group(0) else 1


def cmd_token(a):
    tok = secrets.token_hex(16)
    h = hashlib.sha256(b"desk-token:" + tok.encode()).hexdigest()
    hit = session(a.port, ":addtoken " + h, re.compile(r"\[AUTH\] token hash (added|rejected)"), 5)
    if not hit or hit.group(1) != "added":
        sys.exit("device did not accept the token hash")
    os.makedirs(os.path.dirname(TOKEN_FILE), exist_ok=True)
    fd = os.open(TOKEN_FILE, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(tok + "\n")
    print("token registered and saved to build/desk_token")
    return 0


def cmd_ip(a):
    hit = session(a.port, ":net", re.compile(r"\[NET\] state (\S+) ip (\S*)"), 5)
    if not hit:
        sys.exit("no answer")
    print(hit.group(2) or "(no station IP; state %s)" % hit.group(1))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default=None)
    sub = ap.add_subparsers(dest="cmd", required=True)
    w = sub.add_parser("wifi")
    w.add_argument("--ssid", required=True)
    w.add_argument("--keychain", action="store_true", help="read the password from the macOS keychain")
    sub.add_parser("token")
    sub.add_parser("ip")
    a = ap.parse_args()
    a.port = a.port or default_port()
    return {"wifi": cmd_wifi, "token": cmd_token, "ip": cmd_ip}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
