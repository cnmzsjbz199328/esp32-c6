#!/usr/bin/env python3
"""Time-limited serial capture for the ESP32-C6 native USB-Serial/JTAG port.

SelfTest prints its results only once, ~300 ms after boot, so the port must be
open BEFORE the chip boots. This script opens the port first, then (unless
--no-reset) pulses RTS to hard-reset the chip, and reopens the port
automatically if the USB-Serial/JTAG device drops and re-enumerates.

Never runs open-ended: it always stops after --seconds (or after --until
matches). Raw bytes go to the log file unchanged; a short capture report
(reset method, drops, byte count) goes to stderr.

Optional: --send "s" writes a command to the board after --send-after seconds
and records it in the log as a "[host] sent ..." line; --until stops early
once the given byte string has been seen.
"""
import argparse
import os
import signal
import sys
import time

import serial


def hard_deadline(seconds):
    """Last-resort bound on the whole run. On macOS, closing a tty with unsent
    output can block until the device reads it; a 2 s capture once hung for
    ~640 s that way (P2 re-review). If anything blocks past the deadline, exit."""
    def bail(signum, frame):
        sys.stderr.write(f"\n[serial_capture] hard deadline ({seconds} s) hit, exiting\n")
        os._exit(3)
    signal.signal(signal.SIGALRM, bail)
    signal.alarm(int(seconds) + 1)


def close_quietly(s):
    try:
        s.reset_output_buffer()  # drop unsent bytes so close() has nothing to drain
    except Exception:
        pass
    try:
        s.close()
    except Exception:
        pass


def open_port(port, until):
    while time.time() < until:
        try:
            s = serial.Serial()
            s.port = port
            s.baudrate = 115200
            s.timeout = 0.05
            s.write_timeout = 1.0  # never block past --seconds if the board stops reading
            # USB-Serial/JTAG resets the chip whenever it sees RTS=1 with DTR=0.
            # macOS raises both lines on open, and pyserial then applies DTR
            # before RTS, so asking for (DTR=0, RTS=0) passes through (0, 1)
            # and resets the chip. Open with DTR=1 instead -- (1,1) -> (1,0) --
            # and only then drop DTR, which never passes through (0, 1).
            s.dtr = True
            s.rts = False
            s.open()
            s.dtr = False
            return s
        except (serial.SerialException, OSError):
            time.sleep(0.05)
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("log")
    ap.add_argument("--seconds", type=float, default=40.0)
    ap.add_argument("--no-reset", action="store_true", help="just listen, do not reset the chip")
    ap.add_argument("--send", default=None, help="string to write to the board once")
    ap.add_argument("--send-after", type=float, default=0.0, help="seconds after start to send --send")
    ap.add_argument("--until", default=None, help="stop early once this text has been received")
    ap.add_argument("--quiet", action="store_true", help="do not echo received data to stdout")
    a = ap.parse_args()
    hard_deadline(a.seconds + 10)

    t0 = time.time()
    deadline = t0 + a.seconds
    s = open_port(a.port, deadline)
    if s is None:
        sys.exit("could not open " + a.port)

    if not a.no_reset:
        s.dtr = False
        s.rts = True
        time.sleep(0.1)
        s.rts = False

    drops = 0
    total = 0
    sent = a.send is None
    seen = b""
    until = a.until.encode() if a.until else None
    with open(a.log, "wb") as f:
        while time.time() < deadline:
            if not sent and time.time() - t0 >= a.send_after:
                try:
                    s.write(a.send.encode())
                    sent = True
                    # Record what the host sent, so the log alone shows which
                    # command produced the output that follows.
                    f.write(f"\n[host] sent {a.send!r} at +{time.time() - t0:.1f}s\n".encode())
                    f.flush()
                except (serial.SerialException, OSError):
                    pass
            try:
                b = s.read(8192)
            except (serial.SerialException, OSError):
                drops += 1
                close_quietly(s)
                s = open_port(a.port, deadline)
                if s is None:
                    break
                continue
            if b:
                total += len(b)
                f.write(b)
                f.flush()
                if not a.quiet:
                    sys.stdout.write(b.decode("utf-8", "replace"))
                    sys.stdout.flush()
                if until:
                    seen = (seen + b)[-4096:]
                    if until in seen:
                        break
    if s:
        close_quietly(s)
    sys.stderr.write(
        f"\n[serial_capture] {total} bytes in {time.time() - t0:.1f}s, "
        f"{'no reset' if a.no_reset else 'RTS reset'}, {drops} port drop(s) -> {a.log}\n"
    )


if __name__ == "__main__":
    main()
