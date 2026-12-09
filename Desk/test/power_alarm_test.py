#!/usr/bin/env python3
"""Targeted retest: remote timer cancellation after sleep was inhibited, alarm wake."""
import time
import api_test as a
from l_led_test import Device, check, results
TAG=time.strftime('power_alarm_%Y%m%d_%H%M%S')
d=Device(TAG)
original=a.req('GET','/api/settings')[1]
try:
    print('TAG',TAG,flush=True)
    a.req('POST','/api/timer?action=cancel')
    a.req('POST','/api/settings',{'dim_after_s':600,'countdown_s':600,'led_max':80})
    d.send(':home',.3)
    a.req('POST','/api/timer?action=countdown')
    a.req('POST','/api/timer?action=start')
    d.send(':power-test sleep',1)
    check('timer keeps aged device awake enough to cancel remotely', b'off=1' in d.send(':power-status',.3))
    a.req('POST','/api/timer?action=cancel')
    d.collect(1.2)
    data=d.send(':power-status',.3)
    check('cancel counts as activity, no immediate sleep',b'off=0' in data and b'sleeps=0' in data,repr(data))
    a.req('POST','/api/settings',{'countdown_s':5})
    a.req('POST','/api/timer?action=countdown')
    a.req('POST','/api/timer?action=start')
    d.send(':power-test sleep',.3)
    d.collect(6)
    data=d.send(':power-status',.3)
    check('alarm wakes display without sleeping', b'off=0' in data and b'sleeps=0' in data,repr(data))
    check('alarm LEDs visible', d.led()[0]=='alert')
    d.screenshot('Desk/docs/device/'+TAG+'_alarm.png')
finally:
    a.req('POST','/api/timer?action=cancel')
    a.req('POST','/api/settings',{k:v for k,v in original.items() if k != 'schema'})
    d.send(':home',.3)
    d.close()
print('RESULT %d/%d' % (sum(results),len(results)),flush=True)
raise SystemExit(0 if all(results) else 1)
