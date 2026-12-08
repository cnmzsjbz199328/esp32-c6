#!/usr/bin/env python3
"""L1 E2: serial LED readings, dimming, 30s alarm. Restores changed settings.
DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/l1_led_engine_test.py
Raw serial is saved separately; no reset on open. Only this process owns serial.
"""
import argparse
import json
import tempfile
import re
import sys
import time
from pathlib import Path
import serial
import api_test as a

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--tag', default=time.strftime('%Y%m%d_%H%M%S'))
args = parser.parse_args()
LOG = Path('Desk/logs/l1_led_serial_'+args.tag+'.log')
checks = []
TEMP_ID = 'test.l1raw'
installed = False
prepared = False
s = serial.Serial()
s.port, s.baudrate, s.timeout = '/dev/cu.usbmodem21201', 115200, 0.02
s.dtr, s.rts = True, False
s.open()
s.dtr = False
raw = LOG.open('xb', buffering=0)
raw.write(('[host] L1 run tag='+args.tag+'\n').encode())


def collect(seconds):
    end, buf = time.monotonic() + seconds, b''
    while time.monotonic() < end:
        chunk = s.read(4096)
        if chunk:
            raw.write(chunk)
            buf += chunk
    return buf.decode('utf-8', 'replace')


def send(cmd, seconds=0.08):
    raw.write(('[host] send ' + cmd + '\n').encode())
    s.write((cmd+'\n').encode())
    return collect(seconds)


def reading():
    text = send(':led', 0.10)
    found = re.findall(r'\[LED\] top=(\w+) fx=(\w+) out=([0-9A-F ]+)\r?\n', text)
    if not found:
        raise RuntimeError('LED reading missing: ' + text)
    top, fx, colors = found[-1]
    colors = [tuple(bytes.fromhex(c)) for c in colors.split()]
    stats = re.findall(r'show_us last=(\d+) max=(\d+) count=(\d+)', text)
    return top, fx, colors, tuple(map(int, stats[-1]))


def check(name, ok, detail=''):
    checks.append(bool(ok))
    print('[%s] %s %s' % ('PASS' if ok else 'FAIL', name, detail), flush=True)


def settings(values):
    code = a.req('POST', '/api/settings', values)[0]
    if code != 200:
        raise RuntimeError('settings HTTP ' + str(code))
    collect(0.3)


def timer(action):
    code = a.req('POST', '/api/timer?action='+action)[0]
    if code != 202:
        raise RuntimeError('timer HTTP ' + str(code))
    collect(0.25)


original = a.req('GET', '/api/settings')[1]
original = original.get('settings', original)
fields = ('brightness', 'dim_level', 'dim_after_s', 'led_max', 'countdown_s')
try:
    st = a.status()
    if st['app']['id'] or st['timer']['state'] != 'idle':
        raise RuntimeError('requires idle device; refusing to discard app/timer state')
    if any(app['id']==TEMP_ID for app in a.req('GET','/api/apps')[1]['apps']):
        raise RuntimeError('test.l1raw already exists; refusing to replace it')
    prepared = True
    send(':home')
    settings({'brightness':80, 'dim_level':20, 'dim_after_s':0, 'led_max':255, 'countdown_s':30})
    send('a', 0.3)  # wake via injected key; home below fixes navigation
    send(':home', 0.2)
    # Fx::Raw is exercised by existing app API; seven debug forms below include off.
    for command, fx in [('marker 3','marker'), ('progress 50','progress'), ('busy','busy'),
                        ('flash ok','flash'), ('flash bad','flash'), ('alert','alert'), ('breathe','breathe')]:
        send(':ledfx '+command, 0.03)
        r=reading()
        check('debug '+command, r[0]=='feedback' and r[1]==fx, str(r))
        if fx=='marker':
            check('marker slot/color', r[2][3]==(5,21,70) and sum(any(c) for c in r[2])==1)
        if fx=='progress':
            check('half progress color', r[2]==[(5,21,70)]*4+[(0,0,0)]*4)
        if fx=='flash':
            want=(0,90,21) if command.endswith('ok') else (90,0,0)
            check('flash full-ring result color', r[2]==[want]*8, str(r[2]))
            collect(0.3)
            r=reading()
            check('flash yields after one pulse', r[0]=='system', str(r))
    send(':ledfx off'); r=reading()
    check('debug off restores system', r[0]=='system', str(r))
    send(':ledfx marker 2'); before=reading(); collect(0.4); after=reading()
    check('static output does not call show again', before[3][2]==after[3][2], str((before[3],after[3])))
    settings({'dim_after_s':10})
    send('b', 0.2); send(':home'); send(':ledfx marker 2')
    bright=reading(); collect(10.7); dim=reading()
    check('dim scales FEEDBACK 20/80', bright[2][2]==(5,21,70) and dim[2][2]==(1,5,17), str((bright,dim)))
    send(':ledfx off'); system_dim=reading()
    check('dim scales SYSTEM', sum(any(c) for c in system_dim[2])==1 and (1,5,17) in system_dim[2], str(system_dim))
    send('b',0.2); send(':home'); awake=reading()
    check('wake restores 1/1', (5,21,70) in awake[2], str(awake))
    # Exercise API 1 Raw on APP too, without adding the L3 API 2 fixture.
    with tempfile.TemporaryDirectory(prefix='desk_l1raw_') as directory:
        root=Path(directory)
        (root/'app.json').write_text(json.dumps({'id':TEMP_ID,'name':'L1 Raw','version':'1.0.0','api':1,'caps':['led']}))
        (root/'main.lua').write_text('function init() led.fill(80,40,20) end\nfunction draw() gfx.clear(0) end\n')
        code,_,_=a.install(a.build(directory))
        if code!=200: raise RuntimeError('raw fixture install HTTP '+str(code))
        installed=True
    a.req('POST','/api/apps/launch?id='+TEMP_ID)
    collect(0.4)
    send('b',0.3) # injected key wakes without exiting
    app_bright=reading()
    check('API 1 APP Raw full brightness', app_bright[:2]==('app','raw') and app_bright[2]==[(80,40,20)]*8, str(app_bright))
    collect(10.7)
    app_dim=reading()
    check('dim scales APP 20/80', app_dim[2]==[(20,10,5)]*8, str(app_dim))
    send(':ledfx marker 1'); r=reading()
    check('feedback overrides APP', r[:2]==('feedback','marker'), str(r))
    send(':ledfx off'); r=reading()
    check('feedback off restores APP Raw', r[:2]==('app','raw') and r[2]==[(20,10,5)]*8, str(r))
    send(':stop',0.4)
    a.uninstall(TEMP_ID); installed=False
    timer('countdown'); timer('start')
    collect(30.3)
    rows=[reading() for _ in range(12)]
    check('30s timer owns ALERT', all(r[0:2]==('alert','alert') for r in rows), str(rows))
    colors=[c for r in rows for c in r[2]]
    check('ALERT alternates and ignores dim', (90,25,0) in colors and (0,0,0) in colors and set(colors)<={(90,25,0),(0,0,0)}, str(set(colors)))
    check('show duration <=1000us', max(r[3][1] for r in rows)<=1000, str(rows[-1][3]))
    timer('ack'); timer('cancel')
    send(':home'); send(':ledfx off')
    check('restored idle/home', a.status()['timer']['state']=='idle' and a.status()['screen']=='launcher')
finally:
    send(':ledfx off')
    if prepared:
        timer('cancel')
        if installed:
            send(':stop',0.3)
            a.uninstall(TEMP_ID)
        settings({k:original[k] for k in fields})
        send(':home')
    raw.close()
    s.close()
print('[L1] END passed=%d expected=%d' % (sum(checks),len(checks)), flush=True)
sys.exit(0 if all(checks) else 1)
