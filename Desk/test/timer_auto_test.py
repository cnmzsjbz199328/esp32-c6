#!/usr/bin/env python3
"""E2 one-minute focus transition; serial capture ends before screenshot opens."""
import os
from pathlib import Path
import subprocess
import sys
import time
import api_test as a


def main():
    original = a.req('GET', '/api/settings')[1]
    fields = ('focus_min', 'long_min', 'cycle_len', 'auto_next')
    cap = None
    try:
        code = a.req('POST', '/api/settings', {'focus_min': 1, 'long_min': 1, 'cycle_len': 1, 'auto_next': True})[0]
        if code != 200: raise RuntimeError('settings failed')
        a.req('POST', '/api/timer?action=pomodoro')
        time.sleep(.3)
        cap = subprocess.Popen([sys.executable, 'SelfTest/tools/serial_capture.py', '/dev/cu.usbmodem21201',
            'Desk/logs/c_auto_serial_20261206.log', '--no-reset', '--seconds', '75', '--until', '[TIMER] due'],
            stdout=subprocess.DEVNULL)
        time.sleep(.5)
        if a.req('POST', '/api/timer?action=start')[0] != 202: raise RuntimeError('start failed')
        code = cap.wait(timeout=80)
        cap = None
        if code != 0: raise RuntimeError('capture failed')
        time.sleep(1.2)
        s = a.status()
        good = s['screen'] == 'timer_alarm' and s['timer']['phase'] == 'long_break' and s['timer']['state'] == 'running'
        print('[%s] focus -> long_break automatically; %r' % ('PASS' if good else 'FAIL', s['timer']), flush=True)
        if not good: raise AssertionError('auto transition')
        subprocess.run([sys.executable, 'SelfTest/tools/serial_screenshot.py', '/dev/cu.usbmodem21201',
            'Desk/docs/device/c_focus_alarm.png'], check=True, timeout=20)
        a.req('POST', '/api/timer?action=ack')
        time.sleep(1.2)
        s = a.status()
        good = s['screen'] != 'timer_alarm' and s['timer']['phase'] == 'long_break' and s['timer']['state'] == 'running'
        print('[%s] dismiss keeps next phase running' % ('PASS' if good else 'FAIL'), flush=True)
        if not good: raise AssertionError('ack stopped next phase')
    finally:
        if cap is not None:
            cap.terminate(); cap.wait(timeout=5)
        a.req('POST', '/api/timer?action=cancel')
        a.req('POST', '/api/settings', {k: original[k] for k in fields})


if __name__ == '__main__':
    main()
