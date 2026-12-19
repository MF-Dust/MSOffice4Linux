#!/usr/bin/env python3
"""Verify the M2 JavaScriptCore framework in an installed Darling tree."""
import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import macho_scan as m  # noqa: E402

OFFICE_JS_SYMBOLS = [
    "_JSClassCreate", "_JSClassRelease", "_JSContextGetGlobalContext",
    "_JSContextGetGlobalObject", "_JSContextGroupCreate", "_JSContextGroupRelease",
    "_JSEvaluateScript", "_JSGlobalContextCreateInGroup", "_JSGlobalContextRelease",
    "_JSGlobalContextSetName", "_JSObjectCallAsConstructor", "_JSObjectCallAsFunction",
    "_JSObjectCopyPropertyNames", "_JSObjectGetPrivate", "_JSObjectGetProperty",
    "_JSObjectGetPropertyAtIndex", "_JSObjectHasProperty", "_JSObjectIsConstructor",
    "_JSObjectIsFunction", "_JSObjectMake", "_JSObjectMakeArray", "_JSObjectMakeDate",
    "_JSObjectMakeError", "_JSObjectMakeFunctionWithCallback", "_JSObjectSetPrivate",
    "_JSObjectSetProperty", "_JSObjectSetPropertyAtIndex", "_JSPropertyNameArrayGetCount",
    "_JSPropertyNameArrayGetNameAtIndex", "_JSPropertyNameArrayRelease",
    "_JSStringCopyCFString", "_JSStringCreateWithCFString",
    "_JSStringCreateWithCharacters", "_JSStringCreateWithUTF8CString",
    "_JSStringGetCharactersPtr", "_JSStringGetLength",
    "_JSStringGetMaximumUTF8CStringSize", "_JSStringIsEqualToUTF8CString",
    "_JSStringRelease", "_JSStringRetain", "_JSValueCreateJSONString",
    "_JSValueGetType", "_JSValueIsBoolean", "_JSValueIsNull", "_JSValueMakeBoolean",
    "_JSValueMakeFromJSONString", "_JSValueMakeNull", "_JSValueMakeNumber",
    "_JSValueMakeString", "_JSValueMakeUndefined", "_JSValueProtect",
    "_JSValueToBoolean", "_JSValueToNumber", "_JSValueToObject",
    "_JSValueToStringCopy", "_JSValueUnprotect", "_kJSClassDefinitionEmpty",
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=os.path.join(REPO, "opt/darling-m2/libexec/darling"))
    ap.add_argument("--json", default=None)
    a = ap.parse_args()
    root = a.root
    fw = os.path.join(root, "System/Library/Frameworks/JavaScriptCore.framework")
    result = {
        "framework_path": fw,
        "exists": os.path.isdir(fw),
        "structure": {},
        "binary": None,
        "arch": None,
        "min_os": None,
        "sdk": None,
        "install_name": None,
        "exports": 0,
        "exports_defined": 0,
        "office_js_required": len(OFFICE_JS_SYMBOLS),
        "office_js_missing": [],
        "office_js_present": [],
        "symlinks": {},
        "recursive_deps": [],
        "unresolved_deps": [],
        "errors": [],
    }
    if not result["exists"]:
        print("JavaScriptCore.framework missing")
        if a.json:
            json.dump(result, open(a.json, "w"), indent=1)
        return 1
    # Runtime framework layout: Darling's installed frameworks do not carry
    # Headers (those live in the SDK); they carry the binary, Resources and
    # the Current/Resources/name symlinks.
    expected_paths = [
        "JavaScriptCore", "Resources", "Versions", "Versions/Current",
        "Versions/A", "Versions/A/JavaScriptCore", "Versions/A/Resources",
    ]
    sdk_headers = os.path.join(
        REPO, "upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk",
        "System/Library/Frameworks/JavaScriptCore.framework/Headers")
    result["sdk_headers"] = {"path": sdk_headers, "exists": os.path.isdir(sdk_headers)}
    for p in expected_paths:
        fp = os.path.join(fw, p)
        result["structure"][p] = {
            "exists": os.path.lexists(fp),
            "is_symlink": os.path.islink(fp),
            "target": os.readlink(fp) if os.path.islink(fp) else None,
        }
    for p in ["JavaScriptCore", "Resources", "Versions/Current"]:
        fp = os.path.join(fw, p)
        if os.path.islink(fp):
            result["symlinks"][p] = os.readlink(fp)
    binary = os.path.join(fw, "Versions/A/JavaScriptCore")
    if not os.path.isfile(binary):
        binary = os.path.join(fw, "JavaScriptCore")
    binary = os.path.realpath(binary) if os.path.exists(binary) else binary
    result["binary"] = binary
    if os.path.isfile(binary):
        slices, err = m.parse_macho_file(binary)
        if err:
            result["errors"].append(err)
        for s in slices:
            if s.get("arch") == "x86_64" or result["arch"] is None:
                result["arch"] = s.get("arch")
                result["min_os"] = s.get("min_os")
                result["sdk"] = s.get("sdk")
                result["install_name"] = s.get("install_name")
            result["exports"] += len(s.get("exports", []))
        # exports for x86_64
        for s in slices:
            if s.get("arch") == "x86_64":
                ex = {e["symbol"] for e in s.get("exports", [])}
                result["exports_defined"] = len(ex)
                result["office_js_present"] = sorted(x for x in OFFICE_JS_SYMBOLS if x in ex)
                result["office_js_missing"] = sorted(x for x in OFFICE_JS_SYMBOLS if x not in ex)
                break
    # Recursive dependency closure of JSC itself
    idx = m.DarlingIndex(root)
    if result["install_name"]:
        ex = idx.exports(result["install_name"], "x86_64")
        if ex is not None:
            result["exports_closure"] = len(ex)
        # walk deps
        st, sl, det = idx.slice_status(result["install_name"], "x86_64")
        if st != "ok" or not sl:
            result["errors"].append(f"slice_status {st}: {det}")
        else:
            seen = set()
            unresolved = set()
            stack = [sl]
            while stack:
                cur = stack.pop()
                for d in cur.get("dylibs", []):
                    name = d["install_name"]
                    if name in seen:
                        continue
                    seen.add(name)
                    st2, sl2, det2 = idx.slice_status(name, "x86_64")
                    if st2 == "ok" and sl2:
                        stack.append(sl2)
                    elif m.is_system_library(name):
                        unresolved.add(name)
            result["recursive_deps"] = sorted(seen)
            result["unresolved_deps"] = sorted(unresolved)
    print(f"framework: {fw}")
    print(f"structure all present: {all(v['exists'] for v in result['structure'].values())}")
    print(f"symlinks: {result['symlinks']}")
    print(f"binary: {binary}")
    print(f"arch={result['arch']} min_os={result['min_os']} sdk={result['sdk']} "
          f"install_name={result['install_name']}")
    print(f"exports={result['exports_defined']} closure={result.get('exports_closure')}")
    print(f"office JS symbols: {len(result['office_js_present'])}/{result['office_js_required']} present; "
          f"missing={result['office_js_missing']}")
    print(f"recursive deps={len(result['recursive_deps'])} unresolved={result['unresolved_deps']}")
    if a.json:
        json.dump(result, open(a.json, "w"), indent=1)
    ok = (result["exists"] and result["arch"] == "x86_64" and
          result["install_name"] == "/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/JavaScriptCore" and
          all(v["exists"] for v in result["structure"].values()) and
          not result["office_js_missing"] and not result["unresolved_deps"] and not result["errors"])
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
