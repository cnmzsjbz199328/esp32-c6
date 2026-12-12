#!/usr/bin/env python3
"""One E2 inactivity pass, accelerated deadlines; sleep uses explicit 2s timer wake.
Physical BOOT/PLUS wake and current measurement remain manual acceptance checks.
"""
import time
import argparse
import api_test as a
from l_led_test import Device, check, results
FOLLOWUP = argparse.ArgumentParser()
FOLLOWUP.add_argument('--followup', action='store_true')
FOLLOWUP = FOLLOWUP.parse_args().followup
TAG = time.strftime('power_%Y%m%d_%H%M%S')
d = Device(TAG)
original = a.req('GET', '/api/settings')[1]
try:
    print('TAG', TAG, flush=True)
    if not FOLLOWUP: check('settings default migrated', original['dim_after_s'] == 600, str(original['dim_after_s']))
    assert a.req('POST','/api/settings', {'dim_after_s':600,'led_max':80})[0] == 200
    d.send(':home', .3)
    d.send('a', .3)
    d.send(':home', .3)
    a.req('POST','/api/timer?action=cancel')
    before = a.status()
    d.send(':power-test off', .3)
    r=d.led()
    if not FOLLOWUP: check('blue screen-off warning', r[:2]==('feedback','progress') and any(c[2]>c[0] for c in r[2]), str(r))
    d.collect(6.3)
    check('screen off', a.status()['dimmed'])
    if not FOLLOWUP: check('all LEDs off', all(c==bytes(3) for c in d.led()[2]))
    d.send('b', .05)
    r=d.led()
    if not FOLLOWUP: check('wake blue feedback', r[0]=='feedback' and r[1]=='flash', str(r))
    d.collect(1.1)
    check('screen wakes', not a.status()['dimmed'])
    d.send(':home', .3)
    d.send(':power-test sleep', .3)
    r=d.led()
    if not FOLLOWUP: check('orange sleep warning', r[:2]==('feedback','progress') and any(c[0]>c[1]>c[2] for c in r[2]), str(r))
    data=d.collect(14)
    if not FOLLOWUP: check('entered actual light sleep', b'[POWER] light sleep;' in data)
    # Native USB transport is interrupted by actual sleep. Reopen without reset.
    import serial_screenshot as shot
    d.s.close()
    d.s=shot.open_port('/dev/cu.usbmodem21201'); d.s.timeout=.01
    data=d.send(':power-status', .5)
    check('resumed successfully', b'sleeps=1 result=0 cause=4' in data, repr(data[-600:]))
    deadline=time.monotonic()+30
    status=None
    while time.monotonic()<deadline:
        try:
            status=a.status()
            break
        except Exception:
            time.sleep(1)
    if not FOLLOWUP: check('network restored without reset', status is not None and status['uptime_s'] > before['uptime_s'])
    if not FOLLOWUP: check('screen restored after sleep', status is not None and not status['dimmed'])
    d.screenshot('Desk/docs/device/'+TAG+'_resumed.png')
    a.req('POST','/api/settings', {'countdown_s':600})
    a.req('POST','/api/timer?action=countdown')
    a.req('POST','/api/timer?action=start')
    d.send(':power-test sleep', .3)
    data=d.collect(11)
    check('running timer prevents sleep', b'[POWER] light sleep;' not in data and a.status()['dimmed'])
    a.req('POST','/api/timer?action=cancel')
    d.send('b', .3)
    a.req('POST','/api/settings', {'countdown_s':5})
    a.req('POST','/api/timer?action=countdown')
    a.req('POST','/api/timer?action=start')
    d.send(':power-test sleep', .3)
    d.collect(6)
    check('alarm wakes display and prevents sleep', not a.status()['dimmed'])
    check('alarm LEDs remain visible', d.led()[0]=='alert')
    a.req('POST','/api/timer?action=cancel')
    d.screenshot('Desk/docs/device/'+TAG+'_settings.png')
finally:
    # Restore all writable settings, keep default migration and avoid secrets in output.
    a.req('POST','/api/timer?action=cancel')
    a.req('POST','/api/settings', {k:v for k,v in original.items() if k != 'schema'})
    d.send(':home', .2)
    d.close()
print('RESULT %d/%d' % (sum(results),len(results)), flush=True)
raise SystemExit(0 if all(results) else 1)
