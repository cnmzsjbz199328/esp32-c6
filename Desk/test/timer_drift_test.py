#!/usr/bin/env python3
"""Observe a 600-second timer with one exclusive, bounded serial reader.

Measures host-monotonic receipt times of start/due records. USB/read latency is
part of this software observation; physical display/LED timing is not measured.
"""
import json
import os
import re
import signal
import threading
import time
from pathlib import Path
import api_test as a
import devtool


def main():
    log = Path('Desk/logs/c_final_drift_serial_20261206.log')
    result = Path('Desk/logs/c_final_drift_result_20261206.txt')
    original = a.req('GET', '/api/settings')[1]['countdown_s']
    armed = threading.Event()
    started = threading.Event()
    finished = threading.Event()
    stop = threading.Event()
    events = {}
    errors = []
    port = devtool.open_port(devtool.default_port())
    port.timeout = 0.1
    port.reset_input_buffer()

    def reader():
        pending = b''
        try:
            with log.open('w') as out:
                while not stop.is_set():
                    pending += port.read(1024)
                    while b'\n' in pending:
                        line, pending = pending.split(b'\n', 1)
                        seen = time.monotonic()
                        text = line.decode('utf-8', 'replace')
                        out.write('%.6f %s\n' % (seen, text)); out.flush()
                        if '[BOOT]' in text:
                            errors.append('reset during measurement'); finished.set()
                        if '[TIMER] action=' in text:
                            if 'action=countdown ' in text and not armed.is_set():
                                armed.set()
                            elif 'action=start ' in text and armed.is_set() and not started.is_set():
                                m = re.search(r'mono_us=(\d+)', text)
                                if m: events['start'] = (seen, int(m[1])); started.set()
                            else:
                                errors.append('unexpected timer command: ' + text); finished.set()
                        if '[TIMER] due ' in text:
                            if started.is_set() and 'due' not in events:
                                m = re.search(r'mono_us=(\d+)', text)
                                if m: events['due'] = (seen, int(m[1])); finished.set()
                            else:
                                errors.append('unexpected due record'); finished.set()
        except Exception as e:
            errors.append(str(e)); finished.set()

    thread = threading.Thread(target=reader, daemon=True)
    thread.start()
    try:
        code = a.req('POST', '/api/settings', {'countdown_s': 600})[0]
        if code != 200: raise RuntimeError('settings failed: %s' % code)
        code = a.req('POST', '/api/timer?action=countdown')[0]
        if code != 202: raise RuntimeError('countdown selection failed: %s' % code)
        assert armed.wait(3), 'missing own countdown selection record'
        code = a.req('POST', '/api/timer?action=start')[0]
        if code != 202: raise RuntimeError('start failed: %s' % code)
        assert started.wait(3), 'missing start record'
        time.sleep(1.1)
        initial = a.status()['timer']
        assert initial['state'] == 'running' and initial['phase'] == 'countdown' and 595000 <= initial['remaining_ms'] <= 600000, initial
        deadline = time.monotonic() + 605
        while not finished.wait(.5):
            assert time.monotonic() < deadline, 'due deadline expired'
        assert not errors and 'due' in events, errors
        host_s = events['due'][0] - events['start'][0]
        device_s = (events['due'][1] - events['start'][1]) / 1e6
        passed = abs(host_s - 600) <= 1 and abs(device_s - 600) <= 1
        report = {'passed': passed, 'host_elapsed_s': host_s, 'device_elapsed_s': device_s,
                  'events': events, 'method': 'USB record receipt, 100ms serial timeout; no physical timing instrumentation'}
        result.write_text(json.dumps(report, indent=2) + '\n')
        print(json.dumps(report), flush=True)
        assert passed, '600-second drift exceeded 1 second'
    finally:
        stop.set(); thread.join(2)
        port.reset_output_buffer(); port.close()
        a.req('POST', '/api/timer?action=cancel')
        a.req('POST', '/api/settings', {'countdown_s': original})


if __name__ == '__main__':
    signal.alarm(620)
    main()
