"""Offline checks: incomplete input evidence must never become a passing result."""
import os
import sys
import unittest
import re
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
from measure_upload import analyze_input


def evidence():
    lines = ["[host] input start id=7", "[STORE] receiving package (local) t_ms=100"]
    for t in (110, 210, 310, 410, 490):
        lines.append("[KEYLAT] test id=7 first_ms=%d last_ms=%d flush_ms=%d count=1 max_ms=50" % (t, t, t + 50))
    lines += ["[STORE] install test: OK t_ms=500",
              "[INPUT_TEST] stopped id=7 start_ms=50 end_ms=550 queued=5 dropped=0 remaining=395",
              "[host] input stop id=7 acknowledged"]
    return "\n".join(lines)


class MeasurementTest(unittest.TestCase):
    def test_complete(self):
        self.assertTrue(analyze_input(evidence(), 1)["ok"])

    def test_compact_records(self):
        text = re.sub(r"\[STORE\] receiving package .*t_ms=(\d+)", r"[W] B \1", evidence())
        text = re.sub(r"\[STORE\] install .*: OK t_ms=(\d+)", r"[W] E \1 1", text)
        text = re.sub(r"\[KEYLAT\].*id=(\d+) first_ms=(\d+) last_ms=(\d+) flush_ms=(\d+) count=(\d+) max_ms=(\d+)",
                      r"[K] \1 \2 \3 \4 \5 \6", text)
        text = re.sub(r"\[INPUT_TEST\].*id=(\d+) start_ms=(\d+) end_ms=(\d+) queued=(\d+) dropped=(\d+) remaining=(\d+)",
                      r"[I] S \1 \2 \3 \4 \5 \6", text)
        self.assertTrue(analyze_input(text, 1)["ok"])
        self.assertFalse(analyze_input(text.replace("[W] E 500 1", "[W] E 500 0"), 1)["ok"])

    def test_boundary_worst_is_included(self):
        s = evidence().replace("first_ms=110 last_ms=110", "first_ms=90 last_ms=110").replace("max_ms=50", "max_ms=101", 1)
        self.assertFalse(analyze_input(s, 1)["ok"])
        self.assertEqual(analyze_input(s, 1)["uploads"][0]["worst_ms"], 101)

    def test_missing_consumed_event(self):
        s = "\n".join(l for l in evidence().splitlines() if "first_ms=210" not in l)
        self.assertFalse(analyze_input(s, 1)["ok"])

    def test_missing_summary(self):
        s = "\n".join(l for l in evidence().splitlines() if "INPUT_TEST" not in l)
        self.assertFalse(analyze_input(s, 1)["ok"])

    def test_drop_and_early_completion(self):
        self.assertFalse(analyze_input(evidence().replace("dropped=0", "dropped=1"), 1)["ok"])
        self.assertFalse(analyze_input(evidence().replace("end_ms=550", "end_ms=450"), 1)["ok"])

    def test_ack_and_upload_coverage(self):
        self.assertFalse(analyze_input(evidence().replace("[host] input stop", "[missing] input stop"), 1)["ok"])
        self.assertFalse(analyze_input(evidence(), 2)["ok"])
        self.assertFalse(analyze_input(evidence().replace(": OK ", ": checksum "), 1)["ok"])


if __name__ == "__main__":
    unittest.main()
