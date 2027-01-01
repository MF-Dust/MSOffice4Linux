#!/usr/bin/env python3
"""Track compat regression PASS case sets and verify stage acceptance logs.

Checks exit codes, case-set membership against a baseline (e.g. D8's 211 cases),
duplicate case names, FAIL lines, nonzero "<n> failed" summary counts and the
final COMPAT_RESULT PASS marker, per docs/WORD-EXECUTION-PLAN.md section 10.1.
"""
import argparse
import json
import re
import sys
from pathlib import Path

FAILED_SUMMARY_RES = (re.compile(r"(?<![=\w])([1-9][0-9]*) failed\b"), re.compile(r"\bfailed[=:]\s*([1-9][0-9]*)\b"))
FAIL_LINE_RE = re.compile(r"(^|\s)FAIL(?=\s|$)")


def parse_log_text(text, final_marker="COMPAT_RESULT PASS"):
    lines = text.splitlines()
    passes = []
    fail_lines = []
    nonzero_summaries = []
    non_empty = []
    for idx, line in enumerate(lines, 1):
        stripped = line.strip()
        if stripped:
            non_empty.append(stripped)
        if line.startswith("PASS "):
            name = line[5:].strip()
            passes.append(name)
        elif FAIL_LINE_RE.search(line):
            fail_lines.append({"line": idx, "text": line[:300]})
        for pat in FAILED_SUMMARY_RES:
            m = pat.search(line)
            if m:
                nonzero_summaries.append({"line": idx, "count": int(m.group(1)), "text": line[:200]})
                break
    seen = set()
    duplicates = []
    for name in passes:
        if name in seen and name not in duplicates:
            duplicates.append(name)
        seen.add(name)
    has_final = bool(non_empty) and non_empty[-1] == final_marker
    empty_names = sum(1 for n in passes if not n)
    return {
        "passes": passes,
        "unique_passes": sorted(seen),
        "pass_count": len(passes),
        "unique_pass_count": len(seen),
        "duplicates": sorted(duplicates),
        "empty_name_count": empty_names,
        "fail_lines": fail_lines,
        "nonzero_failed_summaries": nonzero_summaries,
        "has_final_marker": has_final,
        "final_line": non_empty[-1] if non_empty else "",
    }


def read_cases_file(path):
    cases = []
    for raw in Path(path).read_text(encoding="utf-8").splitlines():
        s = raw.strip()
        if not s:
            continue
        cases.append(s[5:] if s.startswith("PASS ") else s)
    return cases


def check_log(args):
    errors = []
    text = Path(args.log).read_text(encoding="utf-8", errors="replace")
    info = parse_log_text(text, args.final_marker)

    rc = None
    if args.rc_file:
        try:
            rc = int(Path(args.rc_file).read_text().strip())
        except Exception as exc:  # noqa: BLE001
            errors.append(f"cannot read rc file: {exc}")
        if rc is not None and rc != args.expect_rc:
            errors.append(f"rc file value {rc} != expected {args.expect_rc}")
    elif args.expect_rc is not None and args.expect_rc != 0:
        # expect_rc only checked against a recorded rc file when no subprocess ran
        pass

    if info["duplicates"]:
        errors.append(f"duplicate PASS case names: {info['duplicates'][:10]}")
    if info["empty_name_count"]:
        errors.append(f"{info['empty_name_count']} PASS lines with empty name")
    if info["fail_lines"]:
        errors.append(f"{len(info['fail_lines'])} FAIL lines found")
    if info["nonzero_failed_summaries"]:
        errors.append("nonzero 'failed' summary found")
    if not info["has_final_marker"]:
        errors.append(f"missing final marker {args.final_marker!r} (last line: {info['final_line'][:80]!r})")

    baseline_total = None
    missing = []
    added = []
    order_preserved = None
    if args.baseline:
        baseline = read_cases_file(args.baseline)
        baseline_total = len(baseline)
        if len(baseline) != len(set(baseline)):
            errors.append("baseline case list itself contains duplicates")
        new_set = set(info["unique_passes"])
        missing = [c for c in baseline if c not in new_set]
        added = [c for c in info["passes"] if c not in set(baseline)]
        new_order = info["passes"]
        order_preserved = [c for c in new_order if c in set(baseline)] == [
            c for c in baseline if c in new_set
        ] and len(new_order) == len(set(new_order))
        if missing:
            errors.append(f"{len(missing)} baseline cases missing: {missing[:10]}")
        if args.strict_order and not order_preserved:
            errors.append("baseline case relative order not preserved")

    if args.min_cases is not None and info["unique_pass_count"] < args.min_cases:
        errors.append(f"unique pass count {info['unique_pass_count']} < min {args.min_cases}")

    result = {
        "ok": not errors,
        "rc": rc,
        "pass_count": info["pass_count"],
        "unique_pass_count": info["unique_pass_count"],
        "duplicates": info["duplicates"],
        "fail_line_count": len(info["fail_lines"]),
        "has_final_marker": info["has_final_marker"],
        "baseline_count": baseline_total,
        "missing_from_baseline": missing,
        "added_count": len(added),
        "added_cases": added,
        "order_preserved": order_preserved,
        "errors": errors,
    }
    out = json.dumps(result, ensure_ascii=False, indent=2, sort_keys=True) + "\n"
    if args.json_out:
        Path(args.json_out).write_text(out, encoding="utf-8")
    else:
        sys.stdout.write(out)
    return 0 if result["ok"] else 1


def compare_logs(args):
    a = parse_log_text(Path(args.first).read_text(encoding="utf-8", errors="replace"), args.final_marker)
    b = parse_log_text(Path(args.second).read_text(encoding="utf-8", errors="replace"), args.final_marker)
    sa, sb = set(a["passes"]), set(b["passes"])
    only_a = sorted(sa - sb)
    only_b = sorted(sb - sa)
    same_order = a["passes"] == b["passes"]
    ok = (
        not only_a
        and not only_b
        and not a["duplicates"]
        and not b["duplicates"]
        and not a["fail_lines"]
        and not b["fail_lines"]
        and a["has_final_marker"]
        and b["has_final_marker"]
        and (same_order or not args.require_same_order)
    )
    result = {
        "ok": ok,
        "equivalent_names": not only_a and not only_b,
        "equivalent_order": same_order,
        "count_first": a["pass_count"],
        "count_second": b["pass_count"],
        "only_in_first": only_a,
        "only_in_second": only_b,
        "duplicates_first": a["duplicates"],
        "duplicates_second": b["duplicates"],
    }
    out = json.dumps(result, ensure_ascii=False, indent=2, sort_keys=True) + "\n"
    sys.stdout.write(out)
    return 0 if ok else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("check", help="check one regression log")
    p.add_argument("log")
    p.add_argument("--rc-file")
    p.add_argument("--expect-rc", type=int, default=0)
    p.add_argument("--baseline", help="file with baseline PASS lines or case names")
    p.add_argument("--strict-order", action="store_true")
    p.add_argument("--min-cases", type=int)
    p.add_argument("--final-marker", default="COMPAT_RESULT PASS")
    p.add_argument("--json-out")
    p.set_defaults(func=check_log)

    c = sub.add_parser("compare", help="compare PASS case sets/orders of two logs")
    c.add_argument("first")
    c.add_argument("second")
    c.add_argument("--require-same-order", action="store_true")
    c.add_argument("--final-marker", default="COMPAT_RESULT PASS")
    c.set_defaults(func=compare_logs)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
