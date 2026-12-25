#!/usr/bin/env python3
"""Compare M1 (baseline) and M2 macho_scan JSON reports for Word/Excel/PowerPoint.

Usage: m2_diff.py [--m1-dir logs/m1] [--m2-dir logs/m2] [--tsv reports/m2/M2-SYMBOL-DIFF.tsv]
"""
import argparse
import collections
import csv
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

APPS = [("word", "20-scan-word"), ("excel", "21-scan-excel"), ("powerpoint", "22-scan-powerpoint")]


def load(path):
    if not os.path.exists(path) and os.path.exists(path + ".zst"):
        import subprocess
        data = subprocess.check_output(["zstd", "-dc", path + ".zst"])
        return json.loads(data)
    return json.load(open(path))


def missing_map(d):
    """Aggregate per (library, symbol) status across all imports."""
    out = {}
    for f in d.get("files", []):
        for imp in f.get("imports", []):
            lib, sym, st = imp.get("library", ""), imp.get("symbol", ""), imp.get("status")
            if st == "ok":
                continue
            key = (lib, sym)
            e = out.setdefault(key, {"status": set(), "refs": 0, "strong": 0, "weak": 0,
                                     "users": set()})
            e["status"].add(st)
            e["refs"] += 1
            if imp.get("weak"):
                e["weak"] += 1
            else:
                e["strong"] += 1
            e["users"].add(f.get("relative_path") or f.get("path"))
    for e in out.values():
        e["status"] = ",".join(sorted(e["status"]))
    return out


def lib_map(d):
    return {l["install_name"]: l for l in d.get("libraries", [])}


def framework_of(lib):
    import re
    m = re.match(r"/System/Library/(?:Private)?Frameworks/([^/]+)\.framework/", lib)
    return m.group(1) if m else ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--m1-dir", default=os.path.join(REPO, "logs/m1"))
    ap.add_argument("--m2-dir", default=os.path.join(REPO, "logs/m2"))
    ap.add_argument("--tsv", default=os.path.join(REPO, "reports/m2/M2-SYMBOL-DIFF.tsv"))
    a = ap.parse_args()
    rows = []
    metrics = ["macho_slices", "files_scanned", "libraries_total", "libraries_missing",
               "libraries_incomplete", "libraries_ok", "libraries_bundle", "libraries_parse_error",
               "libraries_arch_missing", "imports_total", "imports_satisfied",
               "imports_missing_strong", "imports_missing_weak", "imports_unknown",
               "parse_failures", "dependency_closure_direct", "dependency_closure_recursive"]
    for app, stem in APPS:
        p1 = os.path.join(a.m1_dir, stem + ".json")
        p2 = os.path.join(a.m2_dir, stem + ".json")
        if not os.path.isfile(p2):
            print(f"missing M2 scan: {p2}")
            continue
        d1, d2 = load(p1), load(p2)
        s1, s2 = d1["summary"], d2["summary"]
        for m in metrics:
            v1, v2 = s1.get(m), s2.get(m)
            if v1 != v2:
                rows.append({
                    "app": app, "kind": "metric", "library": "", "framework": "", "symbol": "",
                    "m1_status": v1, "m2_status": v2, "refs_m1": "", "refs_m2": "",
                    "startup_m1": "", "startup_m2": "",
                    "detail": f"{m}: {v1} -> {v2}",
                })
            else:
                rows.append({
                    "app": app, "kind": "metric_same", "library": "", "framework": "", "symbol": "",
                    "m1_status": v1, "m2_status": v2, "refs_m1": "", "refs_m2": "",
                    "startup_m1": "", "startup_m2": "",
                    "detail": f"{m}: {v1}",
                })
        m1, m2 = missing_map(d1), missing_map(d2)
        # resolved symbols
        for (lib, sym) in sorted(set(m1) - set(m2)):
            e1 = m1[(lib, sym)]
            rows.append({
                "app": app, "kind": "missing_resolved", "library": lib,
                "framework": framework_of(lib), "symbol": sym,
                "m1_status": e1["status"], "m2_status": "ok",
                "refs_m1": e1["refs"], "refs_m2": 0,
                "startup_m1": "", "startup_m2": "",
                "detail": f"refs_m1={e1['refs']}, users={len(e1['users'])}",
            })
        # newly missing symbols
        for (lib, sym) in sorted(set(m2) - set(m1)):
            e2 = m2[(lib, sym)]
            rows.append({
                "app": app, "kind": "missing_new", "library": lib,
                "framework": framework_of(lib), "symbol": sym,
                "m1_status": "ok", "m2_status": e2["status"],
                "refs_m1": 0, "refs_m2": e2["refs"],
                "startup_m1": "", "startup_m2": "",
                "detail": f"refs_m2={e2['refs']}",
            })
        # status changes for still-missing symbols
        for key in sorted(set(m1) & set(m2)):
            if m1[key]["status"] != m2[key]["status"]:
                rows.append({
                    "app": app, "kind": "status_change", "library": key[0],
                    "framework": framework_of(key[0]), "symbol": key[1],
                    "m1_status": m1[key]["status"], "m2_status": m2[key]["status"],
                    "refs_m1": m1[key]["refs"], "refs_m2": m2[key]["refs"],
                    "startup_m1": "", "startup_m2": "",
                    "detail": "reason/status changed",
                })
        # library-level status changes
        l1, l2 = lib_map(d1), lib_map(d2)
        for lib in sorted(set(l1) | set(l2)):
            st1 = l1.get(lib, {}).get("status", "absent")
            st2 = l2.get(lib, {}).get("status", "absent")
            if st1 != st2:
                rows.append({
                    "app": app, "kind": "library_change", "library": lib,
                    "framework": framework_of(lib), "symbol": "",
                    "m1_status": st1, "m2_status": st2,
                    "refs_m1": len(l1.get(lib, {}).get("missing_strong", [])),
                    "refs_m2": len(l2.get(lib, {}).get("missing_strong", [])),
                    "startup_m1": "", "startup_m2": "",
                    "detail": f"missing_strong {len(l1.get(lib, {}).get('missing_strong', []))} -> "
                              f"{len(l2.get(lib, {}).get('missing_strong', []))}; "
                              f"missing_weak {len(l1.get(lib, {}).get('missing_weak', []))} -> "
                              f"{len(l2.get(lib, {}).get('missing_weak', []))}",
                })

    cols = ["app", "kind", "library", "framework", "symbol", "m1_status", "m2_status",
            "refs_m1", "refs_m2", "startup_m1", "startup_m2", "detail"]
    os.makedirs(os.path.dirname(a.tsv), exist_ok=True)
    with open(a.tsv, "w", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=cols, delimiter="\t", extrasaction="ignore")
        w.writeheader()
        for r in rows:
            w.writerow({k: str(r.get(k, "")).replace("\t", " ").replace("\n", " ") for k in cols})

    # Console summary
    by = collections.defaultdict(list)
    for r in rows:
        by[(r["app"], r["kind"])].append(r)
    for app, _ in APPS:
        print(f"=== {app} ===")
        for k in ["metric", "missing_resolved", "missing_new", "status_change", "library_change"]:
            v = by.get((app, k), [])
            print(f"  {k}: {len(v)}")
            if k in ("missing_resolved", "missing_new", "library_change"):
                for it in v[:15]:
                    if k == "metric":
                        continue
                    print("    ", it["detail"] if k == "metric" else
                          f"{it['framework'] or it['library']} {it['symbol']} {it['m1_status']}->{it['m2_status']} "
                          f"({it['detail']})")
    print("wrote", a.tsv, "rows", len(rows))


if __name__ == "__main__":
    main()
