#!/usr/bin/env python3
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "tools" / "compat_case_track.py"


def run_tool(*args):
    return subprocess.run([sys.executable, "-B", str(TOOL), *map(str, args)],
                          capture_output=True, text=True, timeout=15)


class CaseTrackTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def write(self, name, text):
        p = self.dir / name
        p.write_text(text, encoding="utf-8")
        return p

    def good_log(self, names):
        return "".join(f"PASS {n}\n" for n in names) + "COMPAT_RESULT PASS\n"

    def test_good_log_with_baseline_and_rc(self):
        log = self.write("a.log", self.good_log(["t1", "t2", "t3_new"]))
        base = self.write("base.txt", "PASS t1\nPASS t2\n")
        rc = self.write("a.rc", "0\n")
        r = run_tool("check", log, "--baseline", base, "--rc-file", rc, "--strict-order")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        data = json.loads(r.stdout)
        self.assertTrue(data["ok"])
        self.assertEqual(data["pass_count"], 3)
        self.assertEqual(data["added_count"], 1)
        self.assertTrue(data["order_preserved"])

    def test_missing_baseline_case_fails(self):
        log = self.write("a.log", self.good_log(["t1"]))
        base = self.write("base.txt", "PASS t1\nPASS t2\n")
        r = run_tool("check", log, "--baseline", base)
        self.assertEqual(r.returncode, 1)
        data = json.loads(r.stdout)
        self.assertEqual(data["missing_from_baseline"], ["t2"])

    def test_duplicate_and_fail_and_summary_caught(self):
        log = self.write("a.log",
                         "PASS t1\nPASS t1\nFAIL t2: bad\ndylib fixtures: 1 passed, 1 failed\n")
        r = run_tool("check", log)
        self.assertEqual(r.returncode, 1)
        data = json.loads(r.stdout)
        self.assertIn("t1", data["duplicates"])
        self.assertGreaterEqual(len(data["errors"]), 3)

    def test_bad_rc_file_and_missing_marker(self):
        log = self.write("a.log", "PASS t1\n")
        rc = self.write("a.rc", "126")
        r = run_tool("check", log, "--rc-file", rc)
        self.assertEqual(r.returncode, 1)
        data = json.loads(r.stdout)
        self.assertFalse(data["has_final_marker"])
        self.assertIn("rc file value 126 != expected 0", data["errors"][0])

    def test_passed_equals_summary_not_false_positive(self):
        log = self.write("ok.log", "PASS a\nSUMMARY x passed=34 failed=0\ndylib fixtures: 10 passed, 0 failed\nCOMPAT_RESULT PASS\n")
        r = run_tool("check", log)
        self.assertEqual(r.returncode, 0, r.stdout)
        log2 = self.write("bad.log", "PASS a\nSUMMARY x passed=30 failed=4\nCOMPAT_RESULT PASS\n")
        r2 = run_tool("check", log2)
        self.assertEqual(r2.returncode, 1)

    def test_compare_two_logs(self):
        l1 = self.write("g.log", self.good_log(["a", "b", "c"]))
        l2 = self.write("c.log", self.good_log(["a", "b", "c"]))
        l3 = self.write("d.log", self.good_log(["a", "c", "b"]))
        r = run_tool("compare", l1, l2)
        self.assertEqual(r.returncode, 0)
        r2 = run_tool("compare", l1, l3)
        self.assertEqual(r2.returncode, 0)  # same set, different order allowed by default
        self.assertFalse(json.loads(r2.stdout)["equivalent_order"])
        r3 = run_tool("compare", l1, l3, "--require-same-order")
        self.assertEqual(r3.returncode, 1)


if __name__ == "__main__":
    unittest.main()
