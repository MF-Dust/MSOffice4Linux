#!/usr/bin/env python3
"""Offline symbolizer for M3 guest crash reports.

Reads a report produced by tests/m3/crash_harness.mm and resolves every FRAME
address to:
  - Darling / test binaries with DWARF debug info: function + source file:line
    via llvm-symbolizer (with nm nearest-symbol fallback).
  - Office images (no DWARF): image name + offset from the Mach-O header base
    plus the nearest exported symbol from llvm-nm.
"""

import argparse
import os
import re
import subprocess
import sys


def run(cmd, input_text=None):
    p = subprocess.run(cmd, input=input_text, capture_output=True, text=True)
    return p.stdout, p.stderr, p.returncode


def parse_report(path):
    report = {
        "signal": None,
        "si_code": None,
        "si_addr": None,
        "registers": {},
        "frames": [],
        "images": [],
        "objc": None,
        "cxx": None,
        "raw": "",
    }
    text = open(path, "r", errors="replace").read()
    report["raw"] = text
    section = None
    for line in text.splitlines():
        line = line.rstrip("\n")
        if line.startswith("=== CRASH_SIGNAL ==="):
            section = "signal"
        elif line.startswith("=== UNCAUGHT_OBJECTIVE_C_EXCEPTION ==="):
            section = "objc"
            report["objc"] = {"name": None, "reason": None, "callstack": []}
        elif line.startswith("=== CXX_TERMINATE ==="):
            section = "cxx"
            report["cxx"] = {"type": None}
        elif line.startswith("=== FRAMES ==="):
            section = "frames"
        elif line.startswith("=== END_FRAMES ==="):
            section = None
        elif line.startswith("=== IMAGES ==="):
            section = "images"
        elif line.startswith("=== END_IMAGES ===") or line.startswith("=== END_REPORT ==="):
            section = None
        elif section == "signal":
            if line.startswith("SIGNAL "):
                report["signal"] = int(line.split()[1], 0)
            elif line.startswith("SI_CODE "):
                report["si_code"] = int(line.split()[1], 0)
            elif line.startswith("SI_ADDR "):
                report["si_addr"] = int(line.split()[1], 16)
            elif " " in line:
                key, value = line.split(None, 1)
                try:
                    report["registers"][key] = int(value, 0)
                except ValueError:
                    pass
        elif section == "objc":
            if line.startswith("EXCEPTION_NAME "):
                report["objc"]["name"] = line[len("EXCEPTION_NAME "):]
            elif line.startswith("EXCEPTION_REASON "):
                report["objc"]["reason"] = line[len("EXCEPTION_REASON "):]
            elif line.startswith("OBJC_CALLSTACK "):
                report["objc"]["callstack"].append(line[len("OBJC_CALLSTACK "):])
        elif section == "cxx":
            if line.startswith("CXX_EXCEPTION_TYPE "):
                report["cxx"]["type"] = line[len("CXX_EXCEPTION_TYPE "):]
        elif section == "frames":
            if line.startswith("FRAME "):
                try:
                    report["frames"].append(int(line.split()[1], 16))
                except ValueError:
                    pass
        elif section == "images":
            if line.startswith("IMAGE "):
                m = re.match(r"IMAGE\s+(\d+)\s+base=(0x[0-9a-fA-F]+)\s+slide=(0x[0-9a-fA-F]+)\s+path=(.*)", line)
                if m:
                    report["images"].append({
                        "index": int(m.group(1)),
                        "base": int(m.group(2), 16),
                        "slide": int(m.group(3), 16),
                        "path": m.group(4),
                    })
        else:
            # FRAME lines emitted by the ObjC exception path appear before === FRAMES ===
            if line.startswith("FRAME "):
                try:
                    report["frames"].append(int(line.split()[1], 16))
                except ValueError:
                    pass
    return report


def resolve_host_path(guest_path, prefix, darling_root, build_dir):
    if guest_path.startswith("/Volumes/SystemRoot/"):
        host = guest_path[len("/Volumes/SystemRoot"):]
        return host if os.path.exists(host) else None
    candidates = []
    if guest_path.startswith("/Applications/") or guest_path.startswith("/Library/") or guest_path.startswith("/private/"):
        candidates.append(os.path.join(prefix, guest_path.lstrip("/")))
    if guest_path.startswith("/System/") or guest_path.startswith("/usr/") or guest_path.startswith("/bin/") or guest_path.startswith("/sbin/"):
        candidates.append(os.path.join(darling_root, guest_path.lstrip("/")))
    # native libraries may also be looked up in the host tree /usr/lib/native
    if guest_path.startswith("/usr/lib/native/"):
        candidates.append(guest_path)
    candidates.append(guest_path)
    for c in candidates:
        if os.path.exists(c):
            return c
    return None


class Symbolizer:
    def __init__(self, prefix, darling_root, build_dir):
        self.prefix = prefix
        self.darling_root = darling_root
        self.build_dir = build_dir
        self.nm_cache = {}
        self.sym_cache = {}

    def find_image(self, addr, images):
        chosen = None
        for img in images:
            if img["base"] <= addr:
                if chosen is None or img["base"] > chosen["base"]:
                    chosen = img
        return chosen

    def nm_symbols(self, path):
        if path in self.nm_cache:
            return self.nm_cache[path]
        out, err, rc = run(["llvm-nm", "--defined-only", "--numeric-sort", path])
        symbols = []
        if rc == 0:
            for line in out.splitlines():
                parts = line.split(None, 2)
                if len(parts) >= 3:
                    try:
                        addr = int(parts[0], 16)
                    except ValueError:
                        continue
                    if parts[1].lower() in ("t", "d", "b", "s", "r", "u", "w", "v", "n"):
                        symbols.append((addr, parts[2]))
        symbols.sort(key=lambda x: x[0])
        self.nm_cache[path] = symbols
        return symbols

    def nearest_export(self, path, file_addr):
        syms = self.nm_symbols(path)
        best = None
        for addr, name in syms:
            if addr <= file_addr:
                best = (addr, name)
            else:
                break
        if best is None:
            return None
        return best[1], file_addr - best[0]

    def llvm_symbolize(self, path, file_addrs):
        if not file_addrs:
            return []
        key = (path, tuple(file_addrs))
        if key in self.sym_cache:
            return self.sym_cache[key]
        inp = "\n".join(f"0x{a:x}" for a in file_addrs) + "\n"
        out, err, rc = run(["llvm-symbolizer", f"--obj={path}", "--default-arch=x86_64", "--output-style=GNU", "--inlining"], inp)
        lines = out.splitlines()
        results = []
        if rc == 0:
            for i in range(len(file_addrs)):
                fn = lines[i * 2] if i * 2 < len(lines) else "??"
                loc = lines[i * 2 + 1] if i * 2 + 1 < len(lines) else "??:0:0"
                results.append((fn, loc))
        else:
            results = [("??", "??:0:0")] * len(file_addrs)
        self.sym_cache[key] = results
        return results

    def symbolize_frame(self, addr, images):
        img = self.find_image(addr, images)
        if img is None:
            return f"0x{addr:016x}  [unknown image]"
        host = resolve_host_path(img["path"], self.prefix, self.darling_root, self.build_dir)
        file_addr = addr - img["slide"]
        offset = addr - img["base"]
        name = os.path.basename(img["path"])
        is_office = "/Applications/" in img["path"] and name not in ("Microsoft Word", "Microsoft Excel", "Microsoft PowerPoint") or "/Applications/" in img["path"]
        if host is None:
            return f"0x{addr:016x}  {name}+0x{offset:x}  (host binary not found: {img['path']})"
        fn, loc = self.llvm_symbolize(host, [file_addr])[0]
        resolved_debug = not (fn == "??" and (loc.startswith("??") or loc == "0x0:0:0"))
        nearest = self.nearest_export(host, file_addr)
        nearest_text = ""
        if nearest is not None:
            sym, delta = nearest
            nearest_text = f" nearest={sym}+0x{delta:x}"
        if resolved_debug:
            return f"0x{addr:016x}  {name}+0x{offset:x}  {fn} at {loc}{nearest_text}"
        if is_office:
            if nearest is not None:
                sym, delta = nearest
                return f"0x{addr:016x}  {name}+0x{offset:x}  export={sym}+0x{delta:x}"
            return f"0x{addr:016x}  {name}+0x{offset:x}  [no exported symbol]"
        return f"0x{addr:016x}  {name}+0x{offset:x}  [no debug symbol]{nearest_text}"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("report")
    ap.add_argument("--prefix", default=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "dprefix-m3"))
    ap.add_argument("--darling-root", default=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "opt/darling-m2/libexec/darling"))
    ap.add_argument("--build-dir", default=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build-m2"))
    ap.add_argument("--out")
    args = ap.parse_args()

    report = parse_report(args.report)
    sym = Symbolizer(args.prefix, args.darling_root, args.build_dir)
    lines = []
    lines.append(f"# M3 crash report: {args.report}")
    if report["signal"] is not None:
        lines.append(f"signal={report['signal']} si_code={report['si_code']} si_addr={report['si_addr']:#x}")
    if report["objc"]:
        lines.append(f"objective-c exception: name={report['objc']['name']!r} reason={report['objc']['reason']!r}")
        for i, cs in enumerate(report["objc"]["callstack"]):
            lines.append(f"  objc-callstack[{i}] {cs}")
    if report["cxx"]:
        lines.append(f"c++ terminate: type={report['cxx']['type']!r}")
    if report["registers"]:
        regs = " ".join(f"{k}={v:#x}" for k, v in report["registers"].items() if k in ("RIP", "RSP", "RBP", "RAX", "RDI", "RSI"))
        lines.append(regs)
    lines.append(f"images={len(report['images'])} frames={len(report['frames'])}")
    lines.append("=== SYMBOLIZED FRAMES ===")
    for i, addr in enumerate(report["frames"]):
        lines.append(f"#{i:<2} " + sym.symbolize_frame(addr, report["images"]))
    out = "\n".join(lines) + "\n"
    if args.out:
        open(args.out, "w").write(out)
    else:
        sys.stdout.write(out)


if __name__ == "__main__":
    main()
