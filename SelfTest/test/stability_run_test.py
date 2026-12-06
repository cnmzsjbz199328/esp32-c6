#!/usr/bin/env python3
"""Host regression checks for E3 log verdicts; never opens a serial port."""
import importlib.util
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('stability_run', ROOT / 'tools/stability_run.py')
stability = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stability)


class VerdictTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.original = (ROOT / 'logs/e3_stability_20261206_104117.log').read_bytes()

    def good(self, data, minutes=15):
        checks = stability.evaluate(data, minutes, 30)['checks']
        return all(v for k, v in checks.items() if k != 'full_duration')

    def test_original(self):
        self.assertTrue(self.good(self.original))
        self.assertTrue(stability.evaluate(self.original, 15, 30)['checks']['full_duration'])
        self.assertFalse(stability.evaluate(self.original, 60, 30)['checks']['full_duration'])

    def test_corruptions(self):
        d = self.original
        end = re.search(rb'\[SMOKE\] END[^\n]*\n', d)
        begin = re.search(rb'\[SMOKE\] BEGIN[^\n]*\n', d)
        swapped = d[:begin.start()] + end[0] + d[begin.start():end.start()] + d[end.end():]
        leak_index = iter(range(1000))
        leak = re.sub(rb'(\[MEM\] now\s+free=)\d+',
                      lambda m: m[1] + str(299960 - 64 * next(leak_index)).encode(), d)
        cases = {
            'watchdog': d + b'Task watchdog got triggered\n',
            'FAIL': d + b'[FAIL] injected\n',
            'smoke_fail': d + b'[SMOKE] FAIL injected\n',
            '119_120': d.replace(b'passed=120 expected=120', b'passed=119 expected=120', 1),
            '119_119': d.replace(b'passed=120 expected=120', b'passed=119 expected=119', 1),
            'overview': d.replace(b'overview after', b'overview lost', 1),
            'leak': leak,
            'empty': b'',
            'no_mem': re.sub(rb'\[MEM\] now[^\n]*', b'', d),
            'no_smoke': re.sub(rb'\[SMOKE\][^\n]*', b'', d),
            'missing_end': d[:end.start()] + d[end.end():],
            'wrong_order': swapped,
            'finalized_incomplete': d + b'[stability] END\n',
            'timeout_incomplete': d + b'[stability + 1200.0s] cycle 32: smoke not clean (no END line)\n',
            'final_r_incomplete': d + b"[host] sent 'r' at +1183.0s\n=== Summary: 0 FAIL ===\n",
        }
        for name, data in cases.items():
            with self.subTest(name=name):
                self.assertFalse(self.good(data))

    def test_duration_has_no_tolerance(self):
        result = stability.evaluate(self.original, 20, 30)
        self.assertFalse(result['checks']['full_duration'])


if __name__ == '__main__':
    unittest.main()
