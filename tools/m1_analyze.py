#!/usr/bin/env python3
"""Aggregate M1 Office static analysis from macho_scan JSON + symbol catalog.

Produces:
  * per-app stats JSON (logs/m1/50-m1-analysis.json)
  * reports/m1/M1-MISSING-SYMBOLS.tsv
  * reports/m1/M1-SHARED-GAPS.tsv
  * console summary
"""
import argparse
import collections
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

APPS = [
    ("word", "Microsoft Word.app", "logs/m1/20-scan-word.json"),
    ("excel", "Microsoft Excel.app", "logs/m1/21-scan-excel.json"),
    ("powerpoint", "Microsoft PowerPoint.app", "logs/m1/22-scan-powerpoint.json"),
]
STARTUP_ROLES = {"main_executable", "reachable_from_main"}
SPECIAL_TOKENS = {"@dynamic_lookup", "@self", "@flat_namespace", "@executable", "@unbound"}


def framework_of(lib: str):
    m = re.match(r"/System/Library/(?:Private)?Frameworks/([^/]+)\.framework/", lib)
    if m:
        return m.group(1)
    return None


def canonical_c(symbol: str):
    return symbol[1:] if symbol.startswith("_") else symbol


def is_special(lib: str):
    return lib in SPECIAL_TOKENS or lib.startswith("@ordinal_")


def analyze_app(key, app_dir, scan_path, catalog):
    d = json.load(open(scan_path))
    abort = catalog["abort_symbols"]
    stub_fw = {fw for fw, e in catalog["stub_frameworks"].items() if e.get("is_stub")}
    summary = d["summary"]
    roles = collections.Counter(f.get("role") for f in d["files"])

    # Per-app import aggregation (references, not deduplicated).
    missing = collections.defaultdict(lambda: {
        "refs": 0, "startup_refs": 0, "optional_refs": 0,
        "startup_users": set(), "optional_users": set(),
        "strong": 0, "weak": 0, "reasons": collections.Counter(),
    })
    stub_hits = collections.defaultdict(lambda: {
        "refs": 0, "startup_refs": 0, "optional_refs": 0,
        "startup_users": set(), "optional_users": set(), "library": None, "framework": None,
    })
    abort_hits = collections.defaultdict(lambda: {
        "refs": 0, "startup_refs": 0, "optional_refs": 0,
        "startup_users": set(), "optional_users": set(), "library": None,
        "framework": None, "source": None,
    })
    # library-level info
    lib_by_name = {l["install_name"]: l for l in d["libraries"]}
    for f in d["files"]:
        rel = f.get("relative_path") or f.get("path")
        role = f.get("role")
        startup = role in STARTUP_ROLES
        for imp in f.get("imports", []):
            lib = imp.get("library", "")
            sym = imp.get("symbol", "")
            st = imp.get("status")
            weak = imp.get("weak", False)
            if st != "ok":
                m = missing[(lib, sym)]
                m["refs"] += 1
                if startup:
                    m["startup_refs"] += 1
                    m["startup_users"].add(rel)
                else:
                    m["optional_refs"] += 1
                    m["optional_users"].add(rel)
                if weak:
                    m["weak"] += 1
                else:
                    m["strong"] += 1
                m["reasons"][st] += 1
                continue
            fw = framework_of(lib)
            if fw and fw in stub_fw:
                s = stub_hits[(lib, sym)]
                s["refs"] += 1
                s["library"] = lib
                s["framework"] = fw
                if startup:
                    s["startup_refs"] += 1
                    s["startup_users"].add(rel)
                else:
                    s["optional_refs"] += 1
                    s["optional_users"].add(rel)
            csym = canonical_c(sym)
            if csym in abort:
                a = abort_hits[(lib, sym)]
                a["refs"] += 1
                a["library"] = lib
                a["framework"] = fw or abort[csym].get("framework")
                a["source"] = abort[csym].get("source")
                if startup:
                    a["startup_refs"] += 1
                    a["startup_users"].add(rel)
                else:
                    a["optional_refs"] += 1
                    a["optional_users"].add(rel)

    # Framework counts
    system_present_fws = set()
    system_missing_libs = []
    system_incomplete = []
    for l in d["libraries"]:
        if l["category"] != "system":
            continue
        fw = framework_of(l["install_name"])
        if l["present"] is True:
            if fw:
                system_present_fws.add(fw)
        if l["status"] == "missing":
            system_missing_libs.append(l["install_name"])
        elif l["status"] in ("incomplete", "parse_error", "arch_missing"):
            system_incomplete.append(l)
    linked_bundle = [l for l in d["libraries"] if l["category"] in ("bundle", "external")]
    linked_bundle_fws = sorted({l["install_name"].split("/Versions/")[0].split("/")[-1]
                                for l in linked_bundle if ".framework" in l["install_name"]})
    linked_bundle_dylibs = [l["install_name"] for l in linked_bundle
                            if ".framework" not in l["install_name"]]
    # installed top-level frameworks in app Contents/Frameworks
    installdir = os.path.join(REPO, "samples/office2016/installed/Applications", app_dir)
    fw_dir = os.path.join(installdir, "Contents/Frameworks")
    installed_fw_count = 0
    if os.path.isdir(fw_dir):
        installed_fw_count = sum(1 for n in os.listdir(fw_dir)
                                 if n.endswith(".framework") and os.path.isdir(os.path.join(fw_dir, n)))

    # Startup vs optional file counts
    startup_files = sum(1 for f in d["files"] if f.get("role") in STARTUP_ROLES)
    optional_files = len(d["files"]) - startup_files

    # Missing counts by reference/startup/optional
    missing_refs = sum(v["refs"] for v in missing.values())
    missing_strong_refs = sum(v["strong"] for v in missing.values())
    missing_weak_refs = sum(v["weak"] for v in missing.values())
    missing_startup_refs = sum(v["startup_refs"] for v in missing.values())
    missing_optional_refs = sum(v["optional_refs"] for v in missing.values())
    # missing items (library,symbol) by startup presence
    missing_startup_items = sum(1 for v in missing.values() if v["startup_refs"] > 0)
    missing_optional_only_items = sum(1 for v in missing.values() if v["startup_refs"] == 0)

    # Build per-app missing symbol rows / sets
    missing_rows = []
    for (lib, sym), v in sorted(missing.items(), key=lambda kv: (-kv[1]["refs"], kv[0])):
        fw = framework_of(lib)
        l = lib_by_name.get(lib)
        reason = ",".join(sorted(v["reasons"]))
        missing_rows.append({
            "app": key,
            "library": lib,
            "framework": fw or "",
            "symbol": sym,
            "ref_kind": "strong+weak" if v["strong"] and v["weak"] else ("strong" if v["strong"] else "weak"),
            "reason": reason,
            "refs": v["refs"],
            "startup_refs": v["startup_refs"],
            "optional_refs": v["optional_refs"],
            "startup_users": len(v["startup_users"]),
            "optional_users": len(v["optional_users"]),
            "library_status": l["status"] if l else "unknown",
            "startup_examples": sorted(v["startup_users"])[:3],
            "optional_examples": sorted(v["optional_users"])[:3],
        })

    stub_refs = sum(v["refs"] for v in stub_hits.values())
    stub_startup_refs = sum(v["startup_refs"] for v in stub_hits.values())
    stub_optional_refs = sum(v["optional_refs"] for v in stub_hits.values())
    stub_fws = collections.Counter(v["framework"] for v in stub_hits.values())
    abort_refs = sum(v["refs"] for v in abort_hits.values())
    abort_startup_refs = sum(v["startup_refs"] for v in abort_hits.values())
    abort_optional_refs = sum(v["optional_refs"] for v in abort_hits.values())

    # Missing symbols excluding unresolved optional weak bundle deps? keep full; also
    # provide counts for strong/weak per library.
    by_framework = collections.defaultdict(lambda: {"missing_refs": 0, "missing_strong": 0,
                                                    "missing_weak": 0, "startup_refs": 0,
                                                    "symbols": set()})
    for row in missing_rows:
        fw = row["framework"] or row["library"]
        b = by_framework[fw]
        b["missing_refs"] += row["refs"]
        b["missing_strong"] += sum(1 for _ in [0]) if False else 0
    # recompute per framework accurately from missing dict
    for (lib, sym), v in missing.items():
        fw = framework_of(lib) or lib
        b = by_framework[fw]
        b["missing_refs"] += v["refs"] - (v["refs"] if False else 0)  # placeholder replaced below
    by_framework = collections.defaultdict(lambda: {"missing_refs": 0, "missing_strong": 0,
                                                    "missing_weak": 0, "startup_refs": 0,
                                                    "symbols": set()})
    for (lib, sym), v in missing.items():
        fw = framework_of(lib) or lib
        b = by_framework[fw]
        b["missing_refs"] += v["refs"]
        b["missing_strong"] += v["strong"]
        b["missing_weak"] += v["weak"]
        b["startup_refs"] += v["startup_refs"]
        b["symbols"].add(sym)

    return {
        "app": key,
        "bundle": d.get("bundle"),
        "summary": summary,
        "macho_files": len(d["files"]),
        "macho_slices": summary.get("macho_slices"),
        "startup_files": startup_files,
        "optional_files": optional_files,
        "roles": dict(roles),
        "direct_deps": len(d.get("dependency_closure", {}).get("direct", [])),
        "recursive_deps": len(d.get("dependency_closure", {}).get("recursive", [])),
        "installed_top_level_frameworks": installed_fw_count,
        "linked_bundle_frameworks": linked_bundle_fws,
        "linked_bundle_framework_count": len(linked_bundle_fws),
        "linked_bundle_dylibs": sorted(linked_bundle_dylibs),
        "darling_provided_frameworks": sorted(system_present_fws),
        "darling_provided_framework_count": len(system_present_fws),
        "missing_frameworks": sorted({framework_of(x) or x for x in system_missing_libs}),
        "missing_libraries": system_missing_libs,
        "missing_refs_total": missing_refs,
        "missing_strong_refs": missing_strong_refs,
        "missing_weak_refs": missing_weak_refs,
        "missing_startup_refs": missing_startup_refs,
        "missing_optional_refs": missing_optional_refs,
        "missing_distinct_items": len(missing),
        "missing_startup_items": missing_startup_items,
        "missing_optional_only_items": missing_optional_only_items,
        "missing_by_framework": {
            k: {"missing_refs": v["missing_refs"], "missing_strong": v["missing_strong"],
                "missing_weak": v["missing_weak"], "startup_refs": v["startup_refs"],
                "symbols": len(v["symbols"])}
            for k, v in sorted(by_framework.items(), key=lambda kv: -kv[1]["missing_refs"])
        },
        "stub_export_refs": stub_refs,
        "stub_export_startup_refs": stub_startup_refs,
        "stub_export_optional_refs": stub_optional_refs,
        "stub_export_distinct_symbols": len(stub_hits),
        "stub_export_by_framework": dict(stub_fws.most_common()),
        "abort_refs": abort_refs,
        "abort_startup_refs": abort_startup_refs,
        "abort_optional_refs": abort_optional_refs,
        "abort_distinct_symbols": len(abort_hits),
        "abort_symbols": [
            {"library": v["library"], "symbol": sym, "framework": v["framework"],
             "source": v["source"], "refs": v["refs"],
             "startup_refs": v["startup_refs"], "optional_refs": v["optional_refs"],
             "users": sorted(v["startup_users"] | v["optional_users"])}
            for (_lib, sym), v in sorted(abort_hits.items())
        ],
        "missing_rows": missing_rows,
        "missing_keys": set(missing.keys()),
        "stub_keys": set(stub_hits.keys()),
        "abort_keys": set(abort_hits.keys()),
        "stub_detail": {f"{lib}::{sym}": {
            "refs": v["refs"], "startup_refs": v["startup_refs"],
            "optional_refs": v["optional_refs"], "framework": v["framework"],
        } for (lib, sym), v in stub_hits.items()},
        "abort_detail": {f"{lib}::{sym}": {
            "refs": v["refs"], "startup_refs": v["startup_refs"],
            "optional_refs": v["optional_refs"], "source": v["source"],
        } for (lib, sym), v in abort_hits.items()},
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--catalog", default=os.path.join(REPO, "logs/m1/30-darling-symbol-catalog.json"))
    ap.add_argument("--out-json", default=os.path.join(REPO, "logs/m1/50-m1-analysis.json"))
    ap.add_argument("--missing-tsv", default=os.path.join(REPO, "reports/m1/M1-MISSING-SYMBOLS.tsv"))
    ap.add_argument("--shared-tsv", default=os.path.join(REPO, "reports/m1/M1-SHARED-GAPS.tsv"))
    a = ap.parse_args()
    catalog = json.load(open(a.catalog))
    apps = {}
    for key, app_dir, scan_rel in APPS:
        scan_path = os.path.join(REPO, scan_rel)
        apps[key] = analyze_app(key, app_dir, scan_path, catalog)

    # M1-MISSING-SYMBOLS.tsv
    cols = ["app", "library", "framework", "symbol", "ref_kind", "reason", "refs",
            "startup_refs", "optional_refs", "startup_users", "optional_users",
            "library_status", "startup_examples", "optional_examples"]
    os.makedirs(os.path.dirname(a.missing_tsv), exist_ok=True)
    with open(a.missing_tsv, "w", encoding="utf-8") as f:
        f.write("\t".join(cols) + "\n")
        for key, _, _ in APPS:
            for row in apps[key]["missing_rows"]:
                vals = [row[c] if c not in ("startup_examples", "optional_examples")
                        else ",".join(row[c]) for c in cols]
                f.write("\t".join(str(v).replace("\t", " ").replace("\n", " ") for v in vals) + "\n")

    # Shared gaps across all 3 apps
    common_missing = set.intersection(*(apps[k]["missing_keys"] for k, _, _ in APPS))
    common_stub = set.intersection(*(apps[k]["stub_keys"] for k, _, _ in APPS))
    common_abort = set.intersection(*(apps[k]["abort_keys"] for k, _, _ in APPS))
    # common missing libraries
    common_missing_libs = set.intersection(*(set(apps[k]["missing_libraries"]) for k, _, _ in APPS))

    shared_rows = []
    # library-level shared gaps
    for lib in sorted(common_missing_libs):
        per_app = {}
        for k, _, _ in APPS:
            rows = [r for r in apps[k]["missing_rows"] if r["library"] == lib]
            per_app[k] = {
                "refs": sum(r["refs"] for r in rows),
                "strong": sum(r["refs"] for r in rows if r["ref_kind"] in ("strong", "strong+weak")),
                "weak": sum(r["refs"] for r in rows if r["ref_kind"] in ("weak", "strong+weak")),
                "startup_refs": sum(r["startup_refs"] for r in rows),
                "optional_refs": sum(r["optional_refs"] for r in rows),
                "distinct": len(rows),
            }
        shared_rows.append({
            "kind": "missing_library", "library": lib, "framework": framework_of(lib) or "",
            "symbol": "", "severity": "P0",
            "apps": "word,excel,powerpoint", "app_count": 3,
            "startup_refs_word": per_app["word"]["startup_refs"],
            "startup_refs_excel": per_app["excel"]["startup_refs"],
            "startup_refs_ppt": per_app["powerpoint"]["startup_refs"],
            "detail": f"system framework missing from Darling install; refs word={per_app['word']['refs']}"
                      f"(startup={per_app['word']['startup_refs']}), excel={per_app['excel']['refs']}"
                      f"(startup={per_app['excel']['startup_refs']}), ppt={per_app['powerpoint']['refs']}"
                      f"(startup={per_app['powerpoint']['startup_refs']})",
        })
    # per-symbol common missing
    for (lib, sym) in sorted(common_missing):
        fw = framework_of(lib) or ""
        refs = {k: apps[k]["missing_rows"] for k, _, _ in APPS}
        row_info = []
        ref_kinds = set()
        startup_any = False
        optional_any = False
        reasons = set()
        for k, _, _ in APPS:
            found = None
            for r in apps[k]["missing_rows"]:
                if r["library"] == lib and r["symbol"] == sym:
                    found = r
                    break
            if not found:
                break
            row_info.append((k, found))
            ref_kinds.add(found["ref_kind"])
            startup_any = startup_any or found["startup_refs"] > 0
            optional_any = optional_any or found["optional_refs"] > 0
            reasons.add(found["reason"])
        if len(row_info) != 3:
            continue
        ref_kind = "strong+weak" if "strong" in ref_kinds and "weak" in ref_kinds else \
            ("strong" if "strong" in ref_kinds else "weak")
        shared_rows.append({
            "kind": "missing_strong_symbol" if ref_kind == "strong" else
                    ("missing_weak_symbol" if ref_kind == "weak" else "missing_symbol"),
            "library": lib, "framework": fw, "symbol": sym,
            "severity": "P1" if startup_any else "P2",
            "apps": "word,excel,powerpoint", "app_count": 3,
            "startup_refs_word": dict(row_info)["word"]["startup_refs"],
            "startup_refs_excel": dict(row_info)["excel"]["startup_refs"],
            "startup_refs_ppt": dict(row_info)["powerpoint"]["startup_refs"],
            "detail": f"ref_kind={ref_kind};reasons={','.join(sorted(reasons))};"
                      f"optional_any={optional_any}",
        })
    # common stub-exported symbols
    for (lib, sym) in sorted(common_stub):
        fw = framework_of(lib) or ""
        details = []
        for k, _, _ in APPS:
            d = apps[k]["stub_detail"].get(f"{lib}::{sym}")
            if not d:
                break
            details.append((k, d))
        if len(details) != 3:
            continue
        startup_any = any(d["startup_refs"] > 0 for _, d in details)
        shared_rows.append({
            "kind": "stub_export_satisfied", "library": lib, "framework": fw,
            "symbol": sym, "severity": "P1" if startup_any else "P2",
            "apps": "word,excel,powerpoint", "app_count": 3,
            "startup_refs_word": dict(details)["word"]["startup_refs"],
            "startup_refs_excel": dict(details)["excel"]["startup_refs"],
            "startup_refs_ppt": dict(details)["powerpoint"]["startup_refs"],
            "detail": "Darling exports this symbol from a stub framework (forwarding stub)",
        })
    # common abort-on-call symbols
    for (lib, sym) in sorted(common_abort):
        fw = framework_of(lib) or ""
        details = []
        for k, _, _ in APPS:
            d = apps[k]["abort_detail"].get(f"{lib}::{sym}")
            if not d:
                break
            details.append((k, d))
        if len(details) != 3:
            continue
        startup_any = any(d["startup_refs"] > 0 for _, d in details)
        shared_rows.append({
            "kind": "abort_on_call", "library": lib, "framework": fw,
            "symbol": sym, "severity": "P1" if startup_any else "P2",
            "apps": "word,excel,powerpoint", "app_count": 3,
            "startup_refs_word": dict(details)["word"]["startup_refs"],
            "startup_refs_excel": dict(details)["excel"]["startup_refs"],
            "startup_refs_ppt": dict(details)["powerpoint"]["startup_refs"],
            "detail": "Darling exports this symbol but a call prints not implemented and abort()s",
        })

    scols = ["kind", "library", "framework", "symbol", "severity", "apps", "app_count",
             "startup_refs_word", "startup_refs_excel", "startup_refs_ppt", "detail"]
    with open(a.shared_tsv, "w", encoding="utf-8") as f:
        f.write("\t".join(scols) + "\n")
        for row in shared_rows:
            f.write("\t".join(str(row.get(c, "")).replace("\t", " ").replace("\n", " ")
                              for c in scols) + "\n")

    out = {
        "schema": "darlingoffice.m1_analysis/1",
        "apps": {k: {kk: vv for kk, vv in v.items()
                     if kk not in ("missing_keys", "stub_keys", "abort_keys",
                                   "missing_rows", "stub_detail", "abort_detail")}
                 for k, v in apps.items()},
        "shared": {
            "common_missing_libraries": sorted(common_missing_libs),
            "common_missing_symbols": sorted([f"{l}::{s}" for l, s in common_missing]),
            "common_stub_symbols": sorted([f"{l}::{s}" for l, s in common_stub]),
            "common_abort_symbols": sorted([f"{l}::{s}" for l, s in common_abort]),
            "shared_rows": shared_rows,
        },
    }
    os.makedirs(os.path.dirname(a.out_json), exist_ok=True)
    json.dump(out, open(a.out_json, "w"), indent=1)

    for k, _, _ in APPS:
        v = apps[k]
        print(f"=== {k} ({v['bundle'].get('identifier')}) ===")
        print(f"  macho_files={v['macho_files']} (startup={v['startup_files']}, optional={v['optional_files']})")
        print(f"  direct_deps={v['direct_deps']} recursive_deps={v['recursive_deps']}")
        print(f"  installed_frameworks={v['installed_top_level_frameworks']} "
              f"linked_bundle_frameworks={v['linked_bundle_framework_count']} "
              f"darling_frameworks={v['darling_provided_framework_count']}")
        print(f"  missing_frameworks={v['missing_frameworks']}")
        print(f"  missing refs={v['missing_refs_total']} (strong={v['missing_strong_refs']}, "
              f"weak={v['missing_weak_refs']}; startup={v['missing_startup_refs']}, "
              f"optional={v['missing_optional_refs']}; distinct={v['missing_distinct_items']})")
        print(f"  stub_export refs={v['stub_export_refs']} (startup={v['stub_export_startup_refs']}, "
              f"optional={v['stub_export_optional_refs']}, distinct={v['stub_export_distinct_symbols']}) "
              f"by_fw={v['stub_export_by_framework']}")
        print(f"  abort refs={v['abort_refs']} (startup={v['abort_startup_refs']}, distinct={v['abort_distinct_symbols']})")
        print(f"  missing by framework: " + ", ".join(
            f"{fw}:{d['missing_refs']}" for fw, d in list(v["missing_by_framework"].items())[:8]))
    print("=== shared ===")
    print("common missing libraries:", sorted(common_missing_libs))
    print("common missing symbols:", len(common_missing))
    print("common stub symbols:", len(common_stub), "abort:", len(common_abort))
    print("shared rows:", len(shared_rows))


if __name__ == "__main__":
    main()
