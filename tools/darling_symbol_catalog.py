#!/usr/bin/env python3
"""Build a catalog of Darling stub frameworks and abort-on-call symbols.

Sources:
  * abort-on-call functions found in the Darling source tree
    (CoreText CTNotImplemented/CTFontSPIFailLoud/CTUnimplemented, CoreGraphics
    CGUnimplemented/CGSUnimplemented/CGPrivateFailLoud/CGBitmapContextSPI,
    QuartzCore CAPrivateFailLoud, AppKit NSPrivate* fail-loud helpers);
  * frameworks whose source tree is mostly DarlingStub forwarding stubs,
    plus the WebKit stub framework installed when the webkit component is off.

Usage: darling_symbol_catalog.py [--darling-src DIR] [--installed-root DIR]
                                 [--json OUT] [--tsv OUT]
"""
import argparse
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

SPECIAL_SRC = {
    "Foundation": "src/external/foundation",
    "CoreFoundation": "src/external/corefoundation",
    "Security": "src/external/security",
    "CFNetwork": "src/external/cfnetwork",
    "CoreServices": "src/frameworks/CoreServices",
    "AppKit": "src/external/cocotron/AppKit",
    "CoreGraphics": "src/external/cocotron/CoreGraphics",
    "CoreText": "src/external/cocotron/CoreText",
    "QuartzCore": "src/external/cocotron/QuartzCore",
    "Cocoa": "src/external/cocotron/Cocoa",
    "CoreData": "src/external/cocotron/CoreData",
    "AudioToolbox": "src/CoreAudio/AudioToolbox",
    "SystemConfiguration": "src/external/configd/libSystemConfiguration",
    "CoreAudio": "src/CoreAudio",
    "IOKit": "src/external/IOKitUser",
    "GSS": "src/external/Heimdal",
    "Kerberos": "src/external/Heimdal",
    "Metal": "src/external/metal",
    "OpenGL": "src/frameworks/OpenGL",
    "ImageIO": "src/frameworks/ImageIO",
    "ApplicationServices": "src/frameworks/ApplicationServices",
    "Carbon": "src/frameworks/Carbon",
    "Quartz": "src/frameworks/Quartz",
}

MACRO_RE = re.compile(
    r"\b(NOT_IMPLEMENTED|CG_FAIL_LOUD|CGS_FAIL_LOUD|CA_FAIL_LOUD|FAIL_LOUD)\(([A-Za-z0-9_]+)\)")

# Explicit functions whose body unconditionally prints "not implemented" then
# calls abort() (hand-inspected; not guessed).
EXPLICIT_ABORT = {
    # AppKit
    "NSColorEffectiveUserAccentColor": "src/external/cocotron/AppKit/NSPrivateUnimplemented.m",
    "NSSidebarMetricsForRowSize": "src/external/cocotron/AppKit/NSPrivateFunctions.m",
    "_nsBeginNSPSupport": "src/external/cocotron/AppKit/NSPrivateFunctions.m",
    "_NSLocalizedUserInterfaceWidthFactor": "src/external/cocotron/AppKit/NSLocalizedUserInterface.m",
    "_NSCenteredRectForImage": "src/external/cocotron/AppKit/NSPrivateImageFunctions.m",
    "NSAccessibilityEntryPointActionNames": "src/external/cocotron/AppKit/NSAccessibility.m",
    # CoreGraphics
    "CGBitmapContextCreateWithAlpha": "src/external/cocotron/CoreGraphics/CGBitmapContextSPI.c",
    "CGColorSpaceCreateWithColorSyncProfile": "src/external/cocotron/CoreGraphics/CGUnimplemented.c",
    "CGSSetWindowTags": "src/external/cocotron/CoreGraphics/CGUnimplemented.c",
    # CoreText
    "CTFontCopyLocalizedNameByIDWithLanguages": "src/external/cocotron/CoreText/CTFontNameSPI.c",
    "CTFontCopySampleLettersWithLanguages": "src/external/cocotron/CoreText/CTFontSampleLettersSPI.c",
    "CTFontManagerGetScopeForURL": "src/external/cocotron/CoreText/CTFontManager.m",
    "CTFontManagerEnableFontDescriptors": "src/external/cocotron/CoreText/CTFontManager.m",
    "CTFontCreateCopyOfSystemUIFontWithGrade": "src/external/cocotron/CoreText/CTUnimplemented.c",
}


def framework_for_source_path(rel: str, src_root: str) -> str:
    for fw, d in SPECIAL_SRC.items():
        if rel.startswith(d + "/"):
            return fw
    m = re.match(r"src/(?:private-)?frameworks/(?:dev-stubs/)?([^/]+)/", rel)
    if m:
        return m.group(1)
    if rel.startswith("src/external/"):
        parts = rel.split("/")
        if len(parts) > 3:
            return parts[2]
    return "unknown"


def source_dir_for_framework(fw: str, src_root: str):
    if fw in SPECIAL_SRC:
        d = os.path.join(src_root, SPECIAL_SRC[fw])
        return d if os.path.isdir(d) else None
    for cand in (f"src/frameworks/{fw}", f"src/private-frameworks/{fw}",
                 f"src/frameworks/dev-stubs/{fw}", f"src/external/{fw}"):
        d = os.path.join(src_root, cand)
        if os.path.isdir(d):
            return d
    return None


def scan_framework_stub(fw: str, src_root: str):
    d = source_dir_for_framework(fw, src_root)
    if not d:
        return None
    total = stub = 0
    for dp, dn, fn in os.walk(d):
        if "/.git" in dp or "/tests" in dp or "/test" in dp:
            continue
        for f in fn:
            if not f.endswith((".m", ".mm", ".c", ".cpp", ".cc")):
                continue
            total += 1
            try:
                t = open(os.path.join(dp, f), encoding="utf-8", errors="ignore").read()
            except OSError:
                continue
            if "DarlingStubForwarding" in t or "DarlingStubMethodSignature" in t:
                stub += 1
    ratio = stub / total if total else 0.0
    return {
        "framework": fw,
        "source_dir": os.path.relpath(d, REPO),
        "source_files": total,
        "stub_files": stub,
        "stub_ratio": round(ratio, 3),
        "is_stub": bool(total and ratio >= 0.5),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--darling-src", default=os.path.join(REPO, "upstream/darling"))
    ap.add_argument("--installed-root", default=os.path.join(REPO, "opt/darling/libexec/darling"))
    ap.add_argument("--json", default=None)
    ap.add_argument("--tsv", default=None)
    a = ap.parse_args()

    abort = {}
    src_root = a.darling_src
    cocotron_fw = [
        "src/external/cocotron/CoreText", "src/external/cocotron/CoreGraphics",
        "src/external/cocotron/AppKit", "src/external/cocotron/QuartzCore",
        "src/frameworks",
    ]
    seen_files = set()
    for sub in cocotron_fw:
        base = os.path.join(src_root, sub)
        if not os.path.isdir(base):
            continue
        for dp, dn, fn in os.walk(base):
            if "/.git" in dp or "/tests" in dp or "/external/WebKit" in dp:
                continue
            for f in fn:
                if not f.endswith((".c", ".m", ".mm", ".cpp")):
                    continue
                p = os.path.join(dp, f)
                if p in seen_files:
                    continue
                seen_files.add(p)
                try:
                    t = open(p, encoding="utf-8", errors="ignore").read()
                except OSError:
                    continue
                rel = os.path.relpath(p, src_root)
                for m in MACRO_RE.finditer(t):
                    name = m.group(2)
                    if name in ("name",):
                        continue
                    abort[name] = {
                        "symbol": name,
                        "framework": framework_for_source_path(rel, src_root),
                        "source": rel,
                        "macro": m.group(1),
                        "evidence": "macro expands to fprintf(not implemented)+abort()",
                    }
    for name, rel in EXPLICIT_ABORT.items():
        p = os.path.join(src_root, rel)
        if os.path.isfile(p) and "not implemented" in open(
                p, encoding="utf-8", errors="ignore").read().lower():
            abort[name] = {
                "symbol": name,
                "framework": framework_for_source_path(rel, src_root),
                "source": rel,
                "macro": "explicit",
                "evidence": "function prints not implemented and calls abort()",
            }

    # Framework stub status for frameworks referenced by the Office scans.
    fws = set()
    for p in ("logs/m1/20-scan-word.json", "logs/m1/21-scan-excel.json",
              "logs/m1/22-scan-powerpoint.json"):
        fp = os.path.join(REPO, p)
        if os.path.isfile(fp):
            try:
                d = json.load(open(fp))
                for lib in d.get("libraries", []):
                    m = re.match(r"/System/Library/(?:Private)?Frameworks/([^/]+)\.framework/",
                                 lib["install_name"])
                    if m:
                        fws.add(m.group(1))
            except Exception:
                pass
    fws |= {"WebKit", "AddressBook"}
    stub_info = {}
    for fw in sorted(fws):
        st = scan_framework_stub(fw, src_root)
        if st:
            if fw == "WebKit":
                # Installed framework in this M0 build is the stub framework
                # (src/frameworks/WebKit), not the real WebKit.
                st["is_stub"] = True
                st["note"] = "M0 installed stub WebKit (webkit component not built)"
            stub_info[fw] = st

    catalog = {
        "schema": "darlingoffice.symbol_catalog/1",
        "abort_symbols": abort,
        "stub_frameworks": stub_info,
    }
    if a.json:
        json.dump(catalog, open(a.json, "w"), indent=1, sort_keys=True)
    if a.tsv:
        with open(a.tsv, "w") as f:
            f.write("kind\tname\tframework\tsource\tmacro\tevidence\n")
            for name in sorted(abort):
                e = abort[name]
                f.write(f"abort\t{name}\t{e['framework']}\t{e['source']}\t{e['macro']}\t{e['evidence']}\n")
            for fw in sorted(stub_info):
                e = stub_info[fw]
                f.write(f"stub_framework\t{fw}\t{fw}\t{e['source_dir']}\t\t"
                        f"files={e['source_files']},stub_files={e['stub_files']},"
                        f"ratio={e['stub_ratio']}\n")
    print(f"abort symbols: {len(abort)}")
    print("stub frameworks: " + ", ".join(
        f"{fw}({e['source_files'] and round(e['stub_ratio']*100)}%)"
        for fw, e in sorted(stub_info.items()) if e["is_stub"]))
    print("real/non-stub among scanned: " + ", ".join(
        f"{fw}({round(e['stub_ratio']*100)}%)"
        for fw, e in sorted(stub_info.items()) if not e["is_stub"]))


if __name__ == "__main__":
    main()
