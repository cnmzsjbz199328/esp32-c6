#!/usr/bin/env python3
"""C6 light sleep vs the USB serial link, one trial per keep mask.

  power_sleep_usb_trials.py --port /dev/cu.usbmodemX OUTDIR 0xff 0x00 ...

Each trial: ':power-test keep M', ':power-test sleep 2', then watch the port
(dropped? re-enumerated?) and ask ':power-status' after the wake, reopening
the port if needed. If serial stays silent, one esptool chip-id resets the
board (recorded) before the next trial. Only this process owns the port.
Writes OUTDIR/serial.log (host-stamped) and OUTDIR/results.json.

Optional diagnostics (no reset, no halt):
  --probe-tcl FILE  after each wake run OpenOCD over the board's own USB-JTAG
                    with FILE (register/RAM reads for the flashed ELF); when
                    serial is silent, probe once more after sending a command
  --probe-url URL   fetch URL over Wi-Fi after each wake (is the loop alive?)
  --stop-on-silent  leave a silent board as it is (no reset) and stop, so the
                    state can be examined; reset it afterwards by hand
"""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import subprocess
import sys
import time

import urllib.request

import serial

PY = str(Path.home() / ".venvs/esp32-c6/bin/python")
OPENOCD = Path.home() / "Library/Arduino15/packages/esp32/tools/openocd-esp32/v0.12.0-esp32-20260424"


def probe(a, name, log_note):
    """OpenOCD read-only dump and/or HTTP check; output kept in OUTDIR."""
    out = []
    if a.probe_tcl:
        log_note(f"probe {name}: openocd")
        e = subprocess.run([str(OPENOCD / "bin/openocd"), "-s", str(OPENOCD / "share/openocd/scripts"),
                            "-f", "board/esp32c6-builtin.cfg", "-f", str(a.probe_tcl)],
                           capture_output=True, text=True, timeout=60)
        out.append(e.stdout + e.stderr + f"[openocd exit {e.returncode}]")
    if a.probe_url:
        try:
            with urllib.request.urlopen(a.probe_url, timeout=4) as r:
                out.append(f"[http {r.status}] " + r.read(400).decode(errors="replace"))
        except Exception as ex:
            out.append(f"[http failed] {ex!r}")
    if out:
        (a.outdir / f"probe-{name}.txt").write_text(f"{stamp()}\n" + "\n".join(out) + "\n")


def stamp():
    return datetime.now(timezone.utc).isoformat()


class Port:
    def __init__(self, path, log):
        self.path, self.log, self.s, self.buf, self.lines = path, log, None, b"", []

    def note(self, text):
        self.log.write(f"{stamp()} [host] {text}\n")
        self.log.flush()

    def open(self):
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = self.path, 115200, 0
        s.dtr, s.rts, s.exclusive = True, False, True  # no reset on open
        s.open()
        s.dtr = False
        self.s, self.buf = s, b""

    def close(self):
        if self.s:
            try:
                self.s.close()
            except Exception:
                pass
        self.s = None

    def pump(self, seconds):
        """Read for `seconds`; returns 'lost' if the port vanished, else 'ok'."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            try:
                data = self.s.read(4096)
            except Exception as e:
                if self.buf:
                    self._line(self.buf.decode(errors="replace") + " [partial]")
                    self.buf = b""
                self.note(f"port lost: {e!r}")
                self.close()
                return "lost"
            if data:
                self.buf += data
                while b"\n" in self.buf:
                    line, self.buf = self.buf.split(b"\n", 1)
                    self._line(line.decode(errors="replace").rstrip("\r"))
            time.sleep(0.01)
        return "ok"

    def _line(self, text):
        self.lines.append((time.monotonic(), text))
        self.log.write(f"{stamp()} [c6] {text}\n")
        self.log.flush()

    def send(self, cmd):
        self.note(cmd)
        self.s.write((cmd + "\n").encode())

    def wait_open(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            try:
                self.open()
                self.note("port opened")
                return True
            except Exception:
                time.sleep(0.3)
        return False

    def status(self, wait=2.5):
        if self.s is None:
            return None, ""
        n = len(self.lines)
        self.send(":power-status")
        self.pump(wait)
        for _, text in self.lines[n:]:
            if text.startswith("[POWER] status "):
                return dict(re.findall(r"(\w+)=(\S+)", text)), text
        return None, ""


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", required=True)
    ap.add_argument("outdir", type=Path)
    ap.add_argument("masks", nargs="+")
    ap.add_argument("--probe-tcl", type=Path)
    ap.add_argument("--probe-url")
    ap.add_argument("--stop-on-silent", action="store_true")
    a = ap.parse_args()
    a.outdir.mkdir(parents=True, exist_ok=False)
    results = []
    with (a.outdir / "serial.log").open("x") as log:
        p = Port(a.port, log)
        if not p.wait_open(10):
            sys.exit("port not available")
        p.pump(1.0)
        for i, mask in enumerate(a.masks):
            r = {"trial": i, "mask": mask}
            p.note(f"trial {i}: keep {mask}")
            st, raw = p.status()
            r["before"] = raw
            if st is None:
                r["verdict"] = "no serial before the trial; stopped"
                results.append(r)
                break
            p.send(f":power-test keep {mask}")
            p.pump(0.5)
            p.send(":power-test sleep 2")
            t0 = time.monotonic()
            events = []
            # Screen-off warning 10 s, sleep 2 s, wake: watch up to 20 s.
            while time.monotonic() - t0 < 20:
                if p.s is None:
                    if p.wait_open(0.5):
                        events.append(("reopened", round(time.monotonic() - t0, 2)))
                    continue
                if p.pump(0.2) == "lost":
                    events.append(("lost", round(time.monotonic() - t0, 2)))
            r["port_events"] = events
            r["resumed_live"] = any("resumed result" in text for t, text in p.lines if t >= t0)
            if p.s is None:
                p.wait_open(5)
            st, raw = p.status()
            if st is None:
                p.note("no status after the wake; reopen and ask again")
                p.close()
                p.wait_open(5)
                p.pump(1.0)
                st, raw = p.status()
            r["after"] = raw
            r["serial_after_wake"] = st is not None
            if st is not None:
                probe(a, f"trial{i}-alive", p.note)
            else:
                p.close()
                probe(a, f"trial{i}-silent-a", p.note)
                # Send once more, then look whether the bytes reached the chip.
                if p.wait_open(5):
                    n = len(p.lines)
                    p.send(":power-status")
                    p.pump(1.5)
                    p.close()
                    r["silent_retry_reply"] = any(t.startswith("[POWER] status ") for _, t in p.lines[n:])
                probe(a, f"trial{i}-silent-b", p.note)
                if a.stop_on_silent:
                    p.note("serial silent after the wake: stopping with the board left as it is")
                    r["left_silent"] = True
                    results.append(r)
                    break
                p.note("serial silent after the wake: one esptool chip-id (board reset) to continue")
                e = subprocess.run([PY, "-m", "esptool", "--chip", "esp32c6", "--port", a.port, "chip-id"],
                                   capture_output=True, text=True)
                (a.outdir / f"esptool-trial{i}.txt").write_text(e.stdout + e.stderr + f"\n[exit {e.returncode}]\n")
                r["recovery_reset_exit"] = e.returncode
                time.sleep(2)
                p.wait_open(10)
                p.pump(3.0)
            results.append(r)
            p.note(f"trial {i} result: {json.dumps(r)}")
            p.pump(2.0)
        p.close()
    (a.outdir / "results.json").write_text(json.dumps(results, indent=1) + "\n")
    for r in results:
        print(json.dumps(r))


if __name__ == "__main__":
    main()
