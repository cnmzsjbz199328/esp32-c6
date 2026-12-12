#!/usr/bin/env python3
"""E2 for 2026-12-12 fixes (boot LED, in-app B hold). Run from the repo root:
    DESK_HOST=<board ip> ~/.venvs/esp32-c6/bin/python Desk/test/hold_exit_test.py OUTDIR [skipboot]
Right after a reset for check 1; with "skipboot" it runs checks 2-4 only.
1 boot LED marker without key presses; 2 in-app B hold: no screen bar, ring
progress; 3 long press returns to GAMES with a clean list; 4 led_max 0 keeps
the on-screen fallback. Restores the user's led_max."""
import re, struct, sys, time
from pathlib import Path
sys.path.insert(0, 'SelfTest/tools'); sys.path.insert(0, 'Desk/test')
import serial_screenshot as shot
import api_test as a

OUT = Path(sys.argv[1]); OUT.mkdir(parents=True, exist_ok=True)
log = (OUT / 'serial.log').open('ab', buffering=0)
s = shot.open_port('/dev/cu.usbmodem21201'); s.timeout = .01
results = []
def check(name, ok, detail=''):
    results.append(bool(ok)); print('[%s] %s %s' % ('PASS' if ok else 'FAIL', name, detail), flush=True)
def collect(sec):
    end = time.monotonic() + sec; d = b''
    while time.monotonic() < end:
        b = s.read(4096); log.write(b); d += b
    return d
def send(cmd, wait=.15):
    log.write(('[host] %r\n' % cmd).encode()); s.write(cmd.encode()); return collect(wait)
def led():
    d = send(':led\n', .1); end = time.monotonic() + .6
    while b'[LED] top=' not in d and time.monotonic() < end: d += collect(.03)
    m = re.search(rb'top=(\w+) fx=(\w+) out=([0-9A-F ]+)', d)
    return m[1].decode(), m[2].decode(), m[3].decode().split()
def grab(name=None):
    s.write(b's'); buf = b''; end = time.time() + 4; hdr = b'[SHOT] 128 128 RGB565LE 32768\n'
    while hdr not in buf and time.time() < end: buf += s.read(4096)
    pre, data = buf.split(hdr, 1); log.write(pre)
    while len(data) < 32768 and time.time() < end: data += s.read(32768 - len(data))
    tail = data[32768:]
    while b'[SHOT] END' not in tail and time.time() < end: tail += s.read(4096)
    log.write(tail)
    assert len(data) >= 32768, 'truncated screenshot'
    px = struct.unpack_from('<16384H', data[:32768])
    if name:
        rows = []
        for y in range(128):
            row = []
            for x in range(128):
                v = px[y * 128 + x]; r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
                for _ in range(3): row.extend(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
            for _ in range(3): rows.append(row)
        (OUT / name).write_bytes(shot.png_bytes(384, 384, rows))
    return px
def top_rows(px, n=12): return px[:128 * n]
ACCENT, BAD = 0xFEA9, None

# 1. fresh boot (flash.sh reset it), no keys yet
collect(.3)
SKIP_BOOT = len(sys.argv) > 2
p = send(':power-status\n', .3)
r = led()
if not SKIP_BOOT: check('boot: SYSTEM marker visible without a key press', r[:2] == ('system', 'marker') and any(c != '000000' for c in r[2]), str(r) + ' ' + re.search(rb'\[POWER\][^\r\n]*', p)[0].decode())

st = a.req('GET', '/api/settings')[1]
orig = st['led_max'] if isinstance(st, dict) else None
print('user led_max =', orig)

def to_game():
    send(':home\n', .4)
    # select GAMES on the ring (slot for GAMES is 3), then open the first game
    for _ in range(7):
        r = led()
        lit = [i for i, c in enumerate(r[2]) if c != '000000']
        if lit == [3]: break
        send('b', .25)
    send('a', .5); check('GAMES list open', a.status()['screen'] == 'applist')
    send('a', 1.0); check('game open from list', a.status()['screen'] == 'app')

# 2. in-app holds with LEDs on: no screen change in the top band, ring shows progress
to_game()
for hold in (0.40, 0.55, 0.70):
    send('a', .3)                      # make sure the game is running (start / resume)
    collect(.4)
    before = grab()
    send('D', hold)
    r = led()
    during = grab('hold_%.2f.png' % hold)
    s.write(b'U'); t_screen = a.status()['screen']; collect(.3)
    bar = sum(1 for x in range(128) if during[x] == ACCENT and during[128 + x] == ACCENT)
    text_band = sum(1 for v in top_rows(during) if v == 0xFFFF)
    check('hold %.2fs: ring progress' % hold, r[:2] == ('feedback', 'progress'), str(r[:2]))
    check('hold %.2fs: no top bar / no exit text on screen' % hold, bar == 0 and text_band == 0 and t_screen == 'app', 'accent_px=%d white_px_top12=%d screen=%s' % (bar, text_band, t_screen))
    collect(1.0)                       # a <0.6 s hold is a click (pause); let it settle

# 3. long press returns to the GAMES list, list is clean
send('D', 1.15); send('U', .3)
check('long press returned to GAMES', a.status()['screen'] == 'applist')
px = grab('list_after_exit.png')
check('list top rows are the header colour only', set(px[:256]) == {0x18C8}, str(sorted(set(px[:256]))))

# 4. led_max 0: on-screen fallback still shown
assert a.req('POST', '/api/settings', {'led_max': 0})[0] == 200
try:
    collect(.3); send('a', 1.0); check('game reopened', a.status()['screen'] == 'app')
    send('a', .3); collect(.3)
    send('D', .75); during = grab('hold_led_off.png'); send('U', .3)
    red = sum(1 for x in range(128) for y in (10, 11) if during[y * 128 + x] == 0xFB4B)
    text_px = sum(1 for v in during[:128 * 10] if v == 0xFFFF)
    check('led_max 0: fallback bar + HOLD B TO EXIT drawn', red > 20 and text_px > 20, 'bad_px=%d text_px=%d' % (red, text_px))
    collect(1.0)
finally:
    assert a.req('POST', '/api/settings', {'led_max': orig})[0] == 200
    print('restored led_max =', a.req('GET', '/api/settings')[1]['led_max'])
send(':home\n', .3)
print('%d/%d passed' % (sum(results), len(results)))
