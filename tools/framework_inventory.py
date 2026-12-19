#!/usr/bin/env python3
"""Inventory of the nine M0 target frameworks in an installed Darling tree.

Reads Mach-O metadata (via tools/macho_scan.py) and SDK header counts, and
prints JSON/TSV with: installed binary path, architectures, min OS, SDK,
export counts (total/regular/weak_definition/reexport), direct dylib deps,
and SDK header count. Does not run anything.

Usage: framework_inventory.py [--darling-root DIR] [--sdk DIR] [--json OUT] [--tsv OUT]
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import macho_scan as m  # noqa: E402

FRAMEWORKS = [
    "Foundation", "AppKit", "CoreFoundation", "CoreServices", "CoreGraphics",
    "CoreText", "QuartzCore", "Security", "WebKit",
]


def find_binary(root: str, name: str):
    base = os.path.join(root, "System/Library/Frameworks", f"{name}.framework")
    candidates = []
    versions = os.path.join(base, "Versions")
    if os.path.isdir(versions):
        for v in sorted(os.listdir(versions)):
            candidates.append(os.path.join(versions, v, name))
    candidates += [os.path.join(base, name), os.path.join(base, "Versions/A", name)]
    for c in candidates:
        if os.path.isfile(c):
            return os.path.realpath(c)
    return None


def count_headers(sdk: str, name: str) -> int | None:
    if not sdk:
        return None
    d = os.path.join(sdk, "System/Library/Frameworks", f"{name}.framework")
    if not os.path.isdir(d):
        return None
    n = 0
    for root, _dirs, files in os.walk(d, followlinks=True):
        for f in files:
            if f.endswith((".h", ".hpp")):
                n += 1
    return n


def main():
    here = os.path.dirname(HERE)
    ap = argparse.ArgumentParser()
    ap.add_argument("--darling-root", default=os.path.join(here, "opt/darling/libexec/darling"))
    ap.add_argument("--sdk", default=os.path.join(
        here, "upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"))
    ap.add_argument("--json")
    ap.add_argument("--tsv")
    a = ap.parse_args()

    rows = []
    index = m.DarlingIndex(a.darling_root)
    for name in FRAMEWORKS:
        row = {
            "framework": name,
            "binary": None,
            "slices": [],
            "architectures": [],
            "min_os": None,
            "platform": None,
            "sdk_version": None,
            "exports_total": 0,
            "exports_regular": 0,
            "exports_weak_definition": 0,
            "exports_reexport": 0,
            "effective_exports": 0,
            "dylib_deps": [],
            "reexport_deps": [],
            "weak_deps": [],
            "sdk_headers": count_headers(a.sdk, name),
            "error": None,
        }
        path = find_binary(a.darling_root, name)
        if not path:
            row["error"] = "binary not found"
            rows.append(row)
            continue
        row["binary"] = path
        try:
            slices, err = m.parse_macho_file(path, "", None)
            if err:
                row["error"] = err
            for s in slices:
                row["slices"].append(s["arch"])
                row["architectures"].append(s["arch"])
                if row["min_os"] is None:
                    row["min_os"] = s.get("min_os")
                    row["platform"] = s.get("platform")
                    row["sdk_version"] = s.get("sdk")
                ex = s.get("exports", [])
                row["exports_total"] += len(ex)
                for e in ex:
                    k = e.get("kind")
                    if k == "weak_definition":
                        row["exports_weak_definition"] += 1
                    elif k == "reexport":
                        row["exports_reexport"] += 1
                    else:
                        row["exports_regular"] += 1
                if s["arch"] == "x86_64" or not row["dylib_deps"]:
                    row["dylib_deps"] = [d["install_name"] for d in s.get("dylibs", [])]
                    row["reexport_deps"] = [d["install_name"] for d in s.get("dylibs", [])
                                            if d["load_type"] == "reexport"]
                    row["weak_deps"] = [d["install_name"] for d in s.get("dylibs", [])
                                        if d["load_type"] == "weak"]
            if row["effective_exports"] == 0 and row["binary"]:
                inst = row.get("install_name") or ""
                # derive the install name from the framework binary's own LC_ID_DYLIB
                for s in slices:
                    if s.get("install_name"):
                        inst = s["install_name"]
                        break
                ex_eff = index.exports(inst, "x86_64") if inst else None
                row["effective_exports"] = len(ex_eff) if ex_eff else 0
        except Exception as e:  # noqa: BLE001
            row["error"] = str(e)
        rows.append(row)

    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(rows, f, indent=1, ensure_ascii=False)
            f.write("\n")
    if a.tsv:
        cols = ["framework", "binary", "architectures", "min_os", "platform", "sdk_version",
                "exports_total", "exports_regular", "exports_weak_definition",
                "exports_reexport", "effective_exports", "sdk_headers", "reexport_deps", "weak_deps",
                "dylib_deps", "error"]
        with open(a.tsv, "w", encoding="utf-8") as f:
            f.write("\t".join(cols) + "\n")
            for r in rows:
                vals = [
                    r["framework"], r["binary"] or "", ",".join(r["architectures"]),
                    r["min_os"] or "", r["platform"] or "", r["sdk_version"] or "",
                    r["exports_total"], r["exports_regular"], r["exports_weak_definition"],
                    r["exports_reexport"], r["effective_exports"],
                    r["sdk_headers"] if r["sdk_headers"] is not None else "",
                    ",".join(r["reexport_deps"]), ",".join(r["weak_deps"]),
                    ",".join(r["dylib_deps"]), r["error"] or "",
                ]
                f.write("\t".join(str(v).replace("\t", " ").replace("\n", " ") for v in vals) + "\n")
    for r in rows:
        print(f"{r['framework']:15s} {','.join(r['architectures']) or '-':8s} "
              f"min={r['min_os'] or '-':10s} own={r['exports_total']:6d} "
              f"(weak={r['exports_weak_definition']}, reexp={r['exports_reexport']}) "
              f"effective={r['effective_exports']:6d} "
              f"sdk_headers={r['sdk_headers']} err={r['error'] or ''}")


if __name__ == "__main__":
    main()
