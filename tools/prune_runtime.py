#!/usr/bin/env python3
"""
Audit and build a slimmed Darling runtime prefix for Microsoft Office.

Never modifies upstream/darling or opt/darling-m2. Uses Btrfs reflink
(`cp -a --reflink=always`) when creating the pruned output tree.
"""

import argparse
import json
import os
import plistlib
import re
import shutil
import struct
import subprocess
import sys
from collections import defaultdict, deque

# Mach-O constants
MH_MAGIC_64 = 0xFEEDFACF
MH_CIGAM_64 = 0xCFFAEDFE
FAT_MAGIC = 0xCAFEBABE
FAT_CIGAM = 0xBEBAFECA
FAT_MAGIC_64 = 0xCAFEBABF
FAT_CIGAM_64 = 0xBFBAFECA

LC_LOAD_DYLIB = 0xC
LC_LOAD_WEAK_DYLIB = 0x80000018
LC_REEXPORT_DYLIB = 0x8000001F
LC_LOAD_UPWARD_DYLIB = 0x80000023
LC_LAZY_LOAD_DYLIB = 0x20
DYLIB_CMDS = {
    LC_LOAD_DYLIB,
    LC_LOAD_WEAK_DYLIB,
    LC_REEXPORT_DYLIB,
    LC_LOAD_UPWARD_DYLIB,
    LC_LAZY_LOAD_DYLIB,
}

# Essential launchd plists required for container boot, IPC, XPC, prefs, trust, auth, keychain, certs, display.
ESSENTIAL_LAUNCH_DAEMONS = {
    "com.apple.FileCoordination.plist",
    "com.apple.authd.plist",
    "com.apple.cfprefsd.daemon.plist",
    "com.apple.configd.plist",
    "com.apple.coreservices.launchservicesd.plist",
    # DiskArbitration resolves volume paths over XPC, outside the client's dylib closure.
    "com.apple.diskarbitrationd.plist",
    "com.apple.distnoted.xpc.agent.plist",
    "com.apple.notifyd.plist",
    "com.apple.opendirectoryd.plist",
    "com.apple.pboard.plist",
    "com.apple.runningboard.plist",
    "com.apple.securityd.plist",
    "com.apple.syslogd.plist",
    "com.apple.trustd.plist",
    "com.apple.trustdFileHelper.plist",
    "com.darlinghq.settingsd.plist",
    "org.darlinghq.eventmonitor.plist",
    "org.darlinghq.hostcerts.plist",
    "org.darlinghq.iokitd.plist",
    "org.darlinghq.prefsd.plist",
    "org.darlinghq.shellspawn.plist",
}

ESSENTIAL_LAUNCH_AGENTS = {
    "com.apple.secd.plist",
    "com.apple.trustd.agent.plist",
    "org.darlinghq.loginkeychain.plist",
}

# Minimal guest CLI utilities used by Darling boot, tests, and Office/keychain scripts.
ESSENTIAL_BIN = {
    "bin/bash",
    "bin/cat",
    "bin/chmod",
    "bin/cp",
    "bin/date",
    "bin/echo",
    "bin/hostname",
    "bin/kill",
    "bin/launchctl",
    "bin/ln",
    "bin/ls",
    "bin/mkdir",
    "bin/mldr",
    "bin/mv",
    "bin/ps",
    "bin/pwd",
    "bin/rm",
    "bin/sh",
    "bin/sleep",
    "bin/test",
    "bin/zsh",
    "sbin/launchd",
    "usr/bin/basename",
    "usr/bin/defaults",
    "usr/bin/dirname",
    "usr/bin/env",
    "usr/bin/false",
    "usr/bin/id",
    "usr/bin/killall",
    "usr/bin/open",
    "usr/bin/plutil",
    "usr/bin/printf",
    "usr/bin/security",
    "usr/bin/touch",
    "usr/bin/true",
    "usr/bin/uname",
    "usr/bin/whoami",
    "usr/bin/xattr",
    # WebKit launches this helper as a separate process.
    "usr/libexec/darling-webview-gtk",
}

# Known dlopen'd libraries / backends that won't appear in static Mach-O load commands.
EXTRA_DLOPEN_PREFIXES = (
    "usr/lib/native/",
    "usr/lib/darling/",
    "usr/lib/system/",
    "lib/",
    "usr/libexec/darling",
    "usr/libexec/PlistBuddy",
    "usr/libexec/trustd",
    "usr/libexec/secd",
    "usr/libexec/lsd",
    "usr/libexec/darling-login-keychain",
    "System/Library/CoreServices/CoreTypes.bundle/",
    "System/Library/CoreServices/SystemVersion.plist",
    "System/Library/CoreServices/SystemVersionCompat.plist",
    "System/Library/CoreServices/launchservicesd",
    "System/Library/CoreServices/cfprefsd",
    "System/Library/CoreServices/Finder.app",  # checked below; actually prunable
)


def parse_macho_deps(path):
    """Return list of LC_LOAD_* dylib install names from a Mach-O or fat binary."""
    deps = []
    try:
        with open(path, "rb") as f:
            data = f.read(65536)
    except OSError:
        return deps
    if len(data) < 32:
        return deps

    magic = struct.unpack_from("<I", data, 0)[0]
    slices = []
    if magic == MH_MAGIC_64:
        slices.append(0)
    elif magic in (FAT_CIGAM, FAT_MAGIC, FAT_CIGAM_64, FAT_MAGIC_64):
        endian = ">" if magic in (FAT_CIGAM, FAT_CIGAM_64) else "<"
        nfat = struct.unpack_from(endian + "I", data, 4)[0]
        is64 = magic in (FAT_CIGAM_64, FAT_MAGIC_64)
        off = 8
        for _ in range(min(nfat, 16)):
            if is64:
                if off + 32 > len(data):
                    break
                cputype, _, slice_off, _, _ = struct.unpack_from(endian + "IIQQI", data, off)
                off += 32
            else:
                if off + 20 > len(data):
                    break
                cputype, _, slice_off, _, _ = struct.unpack_from(endian + "IIIII", data, off)
                off += 20
            # x86_64 = 0x01000007
            if cputype == 0x01000007:
                slices.append(slice_off)
                break
        if not slices:
            return deps
    else:
        return deps

    try:
        with open(path, "rb") as f:
            for base in slices:
                f.seek(base)
                hdr = f.read(32)
                if len(hdr) < 32:
                    continue
                m, _, _, _, ncmds, sizeofcmds, _, _ = struct.unpack("<IIIIIIII", hdr)
                if m != MH_MAGIC_64:
                    continue
                cmds = f.read(min(sizeofcmds, 1024 * 1024))
                pos = 0
                for _ in range(ncmds):
                    if pos + 8 > len(cmds):
                        break
                    cmd, cmdsize = struct.unpack_from("<II", cmds, pos)
                    if cmdsize < 8 or pos + cmdsize > len(cmds):
                        break
                    if cmd in DYLIB_CMDS and cmdsize >= 24:
                        str_off = struct.unpack_from("<I", cmds, pos + 8)[0]
                        if str_off < cmdsize:
                            end = cmds.find(b"\x00", pos + str_off, pos + cmdsize)
                            if end == -1:
                                end = pos + cmdsize
                            name = cmds[pos + str_off : end].decode("utf-8", "replace")
                            if name:
                                deps.append(name)
                    pos += cmdsize
    except OSError:
        pass
    return deps


def resolve_guest_path(darling_root, guest_path):
    """Resolve a guest absolute path inside darling_root, returning rel path if present."""
    if not guest_path.startswith("/"):
        return None
    rel = guest_path.lstrip("/")
    full = os.path.join(darling_root, rel)
    if os.path.lexists(full):
        return rel
    return None


def collect_symlink_chain(darling_root, rel):
    """Return rel and all intermediate symlinks/target inside darling_root."""
    seen = set()
    cur = rel
    while cur and cur not in seen:
        seen.add(cur)
        full = os.path.join(darling_root, cur)
        if not os.path.islink(full):
            break
        target = os.readlink(full)
        if os.path.isabs(target):
            nxt = target.lstrip("/")
        else:
            nxt = os.path.normpath(os.path.join(os.path.dirname(cur), target))
        if nxt.startswith(".."):
            break
        cur = nxt
    return seen


def extract_plist_executables(plist_path):
    """Return list of guest executable paths referenced by a launchd plist."""
    out = []
    try:
        with open(plist_path, "rb") as f:
            pl = plistlib.load(f)
    except Exception:
        return out
    prog = pl.get("Program")
    if isinstance(prog, str) and prog.startswith("/"):
        out.append(prog)
    args = pl.get("ProgramArguments")
    if isinstance(args, list) and args and isinstance(args[0], str) and args[0].startswith("/"):
        out.append(args[0])
    return out


def collect_runtime_logs_libs(paths):
    libs = set()
    for p in paths:
        if not os.path.isfile(p):
            continue
        try:
            with open(p, "r", errors="replace") as f:
                for line in f:
                    m = re.search(r"path=(/(?:System|usr|Library)/.*)$", line.strip())
                    if m:
                        libs.add(m.group(1))
        except OSError:
            pass
    return libs


def collect_scan_libs(paths):
    libs = set()
    for p in paths:
        if not os.path.isfile(p):
            continue
        try:
            if p.endswith(".zst"):
                text = subprocess.check_output(["zstdcat", p], text=True, errors="replace")
            else:
                text = open(p, "r", errors="replace").read()
            for line in text.splitlines()[1:]:
                parts = line.split("\t")
                if parts and parts[0].startswith(("/System/", "/usr/", "/Library/")):
                    libs.add(parts[0])
        except Exception:
            pass
    return libs


def framework_bundle_root(rel):
    """If rel is inside a *.framework bundle, return the framework root dir."""
    parts = rel.split("/")
    for i, part in enumerate(parts):
        if part.endswith(".framework"):
            return "/".join(parts[: i + 1])
    return None


def main():
    ap = argparse.ArgumentParser(description="Audit and prune Darling runtime for Office.")
    ap.add_argument("--source", default="opt/darling-m2", help="Source Darling install prefix")
    ap.add_argument("--output", default="opt/darling-slim", help="Target slim prefix (for --apply)")
    ap.add_argument("--runtime-log", action="append", default=[], help="Crash/image log with path=... lines")
    ap.add_argument("--scan-tsv", action="append", default=[], help="macho_scan libs.tsv(.zst) file")
    ap.add_argument("--apply", action="store_true", help="Create pruned Btrfs reflink copy at --output")
    ap.add_argument("--manifest", help="Write JSON manifest of kept/pruned classification")
    ap.add_argument("--dry-run", action="store_true", help="Report only (default when --apply is not set)")
    args = ap.parse_args()

    src = os.path.abspath(args.source)
    droot = os.path.join(src, "libexec", "darling")
    if not os.path.isdir(droot):
        print(f"ERROR: {droot} does not exist", file=sys.stderr)
        return 1

    runtime_guest_libs = collect_runtime_logs_libs(args.runtime_log)
    scan_guest_libs = collect_scan_libs(args.scan_tsv)

    # Seed Mach-O dependency closure.
    office_seed_rels = set()
    for g in runtime_guest_libs | scan_guest_libs:
        r = resolve_guest_path(droot, g)
        if r:
            office_seed_rels |= collect_symlink_chain(droot, r)

    # Boot seeds: launchd plists and their executables, CLI essentials, dyld.
    boot_seed_rels = set()
    for p in ESSENTIAL_BIN:
        if os.path.lexists(os.path.join(droot, p)):
            boot_seed_rels |= collect_symlink_chain(droot, p)

    daemon_plists = []
    for name in sorted(ESSENTIAL_LAUNCH_DAEMONS):
        rel = f"System/Library/LaunchDaemons/{name}"
        full = os.path.join(droot, rel)
        if os.path.lexists(full):
            boot_seed_rels.add(rel)
            daemon_plists.append(full)
    for name in sorted(ESSENTIAL_LAUNCH_AGENTS):
        rel = f"System/Library/LaunchAgents/{name}"
        full = os.path.join(droot, rel)
        if os.path.lexists(full):
            boot_seed_rels.add(rel)
            daemon_plists.append(full)

    for pl in daemon_plists:
        for exe in extract_plist_executables(pl):
            r = resolve_guest_path(droot, exe)
            if r:
                boot_seed_rels |= collect_symlink_chain(droot, r)

    for extra in ("usr/lib/dyld", "usr/lib/libSystem.B.dylib", "usr/lib/libc++.1.dylib", "usr/lib/libobjc.A.dylib"):
        if os.path.lexists(os.path.join(droot, extra)):
            boot_seed_rels |= collect_symlink_chain(droot, extra)

    # Expand recursive Mach-O closure separately for office vs boot.
    def expand_closure(seeds):
        visited = set(seeds)
        q = deque(seeds)
        while q:
            rel = q.popleft()
            full = os.path.join(droot, rel)
            if not os.path.isfile(full) or os.path.islink(full):
                continue
            for dep in parse_macho_deps(full):
                if dep.startswith(("@rpath", "@loader_path", "@executable_path")):
                    continue
                r = resolve_guest_path(droot, dep)
                if not r:
                    continue
                for item in collect_symlink_chain(droot, r):
                    if item not in visited:
                        visited.add(item)
                        q.append(item)
        return visited

    office_closure = expand_closure(office_seed_rels)
    boot_closure = expand_closure(boot_seed_rels)

    # Track framework roots that are actually required (keep their Info.plist/Resources/symlinks).
    needed_frameworks = set()
    for rel in office_closure | boot_closure:
        fw = framework_bundle_root(rel)
        if fw:
            needed_frameworks.add(fw)

    # Classify every file/symlink inside opt/darling-m2 (excluding top-level host launcher separately).
    kept_cats = {"office_runtime", "container_boot", "system_resources", "host_launcher"}
    stats = defaultdict(lambda: {"files": 0, "symlinks": 0, "bytes": 0})
    prunable_files = []
    kept_files = []

    def classify_darling_rel(rel):
        # 1. Explicitly prunable apps (even if Finder is in CoreServices, keep CoreServices metadata only)
        if rel.startswith(("Applications/Chess.app", "Applications/TextEdit.app",
                           "Applications/Utilities/", "Applications/System Preferences.app")):
            return "prunable_apps"
        if rel.startswith("System/Library/CoreServices/Finder.app"):
            return "prunable_apps"

        # 2. Dev / headers / static libs / docs
        if rel.startswith(("Library/Developer/", "Library/Documentation/", "usr/include/", "usr/local/include/")):
            return "prunable_dev"
        if rel.endswith(".a") or (rel.endswith(".h") and not rel.startswith("private/etc/")):
            return "prunable_dev"

        # 3. Direct office runtime closure (highest priority for libs)
        if rel in office_closure:
            return "office_runtime"

        # 4. Boot closure (launchd, mldr, essential daemons, CLI tools, their dylibs)
        if rel in boot_closure:
            return "container_boot"

        # 5. Host/native libs, ELF helpers, CoreServices metadata, LaunchDaemons/Agents kept set
        if rel.startswith(("usr/lib/native/", "lib/", "usr/lib/darling/", "usr/lib/system/",
                           "usr/libexec/darling/", "usr/libexec/darling-hostcerts/")):
            return "container_boot"
        # /dev and /usr/share/zoneinfo are links into /Volumes/SystemRoot.
        # Their targets only resolve in the guest, so keep the links themselves.
        if rel in ("dev", "usr/libexec/path_helper", "usr/libexec/PlistBuddy"):
            return "container_boot"
        if rel.startswith(("private/etc/", "private/var/")):
            return "container_boot"
        if rel.startswith("System/Library/CoreServices/"):
            # Keep CoreServices core files/plists/daemons; prune unrelated bundled helper apps if large
            if rel.startswith("System/Library/CoreServices/SystemVersion"):
                return "system_resources"
            return "container_boot"

        # 6. Essential system resources (ICU, fonts, Security, OpenSSL, locale, utf8, ColorSync, zoneinfo)
        if rel == "usr/share/zoneinfo" or rel.startswith((
            "usr/share/icu/",
            "System/Library/Fonts/",
            "System/Library/ColorSync/",
            "System/Library/Security/",
            "System/Library/OpenSSL/",
            "usr/share/locale/",
            "usr/share/utf8encodings/",
            "usr/share/zoneinfo/",
            "usr/share/local/",
        )):
            return "system_resources"

        # 7. Keep Resources/Info.plist/Version symlinks inside needed frameworks
        fw = framework_bundle_root(rel)
        if fw and fw in needed_frameworks:
            # Skip Headers/Modules/Documentation inside needed frameworks
            if any(seg in ("Headers", "PrivateHeaders", "Modules") for seg in rel.split("/")):
                return "prunable_dev"
            return "office_runtime"

        # 8. Prunable CLI / docs / vim / zsh / man / groff / terminfo / dict / file / i18n
        if rel.startswith((
            "usr/share/vim/",
            "usr/share/man/",
            "usr/man/",
            "usr/info/",
            "usr/share/doc/",
            "usr/share/groff/",
            "usr/share/zsh/",
            "usr/share/terminfo/",
            "usr/share/file/",
            "usr/share/dict/",
            "usr/share/calendar/",
            "usr/share/i18n/",
            "usr/share/cups/",
            "usr/share/licenses/",
            "usr/share/misc/",
            "usr/share/recon/",
            "usr/lib/zsh/",
        )):
            return "prunable_cli_docs"

        if rel.startswith(("usr/bin/", "usr/sbin/", "bin/", "sbin/")):
            return "prunable_cli_docs"

        # 9. Unused frameworks, PrivateFrameworks, swift, duplicate dylibs
        if rel.startswith(("System/Library/Frameworks/", "System/Library/PrivateFrameworks/",
                           "System/iOSSupport/", "usr/lib/")):
            return "prunable_unused_libs"

        return "prunable_other"

    total_files = 0
    total_symlinks = 0
    total_bytes = 0

    for dirpath, dirnames, filenames in os.walk(src):
        for fn in filenames:
            full = os.path.join(dirpath, fn)
            rel_top = os.path.relpath(full, src)
            is_link = os.path.islink(full)
            sz = 0
            if not is_link:
                try:
                    sz = os.path.getsize(full)
                except OSError:
                    continue
                total_files += 1
                total_bytes += sz
            else:
                total_symlinks += 1

            if rel_top.startswith("libexec/darling/"):
                drel = rel_top[len("libexec/darling/"):]
                cat = classify_darling_rel(drel)
            else:
                cat = "host_launcher"

            if is_link:
                stats[cat]["symlinks"] += 1
            else:
                stats[cat]["files"] += 1
                stats[cat]["bytes"] += sz

            if cat in kept_cats:
                kept_files.append((rel_top, cat, sz))
            else:
                prunable_files.append((rel_top, cat, sz))

    # Print summary table
    kept_bytes = sum(stats[c]["bytes"] for c in kept_cats)
    kept_count = sum(stats[c]["files"] for c in kept_cats)
    kept_links = sum(stats[c]["symlinks"] for c in kept_cats)
    prune_bytes = total_bytes - kept_bytes
    prune_count = total_files - kept_count
    prune_links = total_symlinks - kept_links

    print(f"=== Darling Runtime Classification: {src} ===")
    print(f"Seeds: runtime_logs={len(runtime_guest_libs)} scan_tsv={len(scan_guest_libs)} "
          f"office_closure={len(office_closure)} boot_closure={len(boot_closure)} "
          f"needed_frameworks={len(needed_frameworks)}")
    print()
    print(f"{'Category':24s} {'Keep?':6s} {'Files':>7s} {'Links':>7s} {'Size (MiB)':>12s} {'Share':>7s}")
    print("-" * 68)
    for cat in sorted(stats.keys(), key=lambda c: (-int(c in kept_cats), -stats[c]["bytes"])):
        st = stats[cat]
        k = "KEEP" if cat in kept_cats else "PRUNE"
        pct = 100.0 * st["bytes"] / total_bytes if total_bytes else 0.0
        print(f"{cat:24s} {k:6s} {st['files']:7d} {st['symlinks']:7d} {st['bytes']/1048576:12.2f} {pct:6.1f}%")
    print("-" * 68)
    print(f"{'TOTAL (before)':24s} {'':6s} {total_files:7d} {total_symlinks:7d} {total_bytes/1048576:12.2f} 100.0%")
    print(f"{'SLIM (after)':24s} {'KEEP':6s} {kept_count:7d} {kept_links:7d} {kept_bytes/1048576:12.2f} "
          f"{100.0*kept_bytes/total_bytes if total_bytes else 0:.1f}%")
    print(f"{'SAVED':24s} {'PRUNE':6s} {prune_count:7d} {prune_links:7d} {prune_bytes/1048576:12.2f} "
          f"{100.0*prune_bytes/total_bytes if total_bytes else 0:.1f}%")

    if args.manifest:
        os.makedirs(os.path.dirname(os.path.abspath(args.manifest)), exist_ok=True)
        manifest = {
            "source": src,
            "output": os.path.abspath(args.output),
            "seeds": {
                "runtime_libs_count": len(runtime_guest_libs),
                "runtime_libs": sorted(runtime_guest_libs),
                "scan_libs_count": len(scan_guest_libs),
                "scan_libs": sorted(scan_guest_libs),
                "office_closure_count": len(office_closure),
                "boot_closure_count": len(boot_closure),
                "needed_frameworks": sorted(needed_frameworks),
            },
            "summary": {
                "before_files": total_files,
                "before_symlinks": total_symlinks,
                "before_bytes": total_bytes,
                "after_files": kept_count,
                "after_symlinks": kept_links,
                "after_bytes": kept_bytes,
                "saved_bytes": prune_bytes,
                "saved_pct": round(100.0 * prune_bytes / total_bytes, 2) if total_bytes else 0.0,
            },
            "categories": {k: dict(v, keep=(k in kept_cats)) for k, v in stats.items()},
            "pruned_sample_top50": [
                {"path": p, "category": c, "bytes": s}
                for p, c, s in sorted(prunable_files, key=lambda x: -x[2])[:50]
            ],
        }
        with open(args.manifest, "w") as f:
            json.dump(manifest, f, indent=2)
        print(f"\nManifest written: {args.manifest}")

    if args.apply:
        dst = os.path.abspath(args.output)
        if dst == src:
            print("ERROR: --output must differ from --source", file=sys.stderr)
            return 1
        print(f"\nApplying prune: reflink copy {src} -> {dst}")
        if os.path.exists(dst):
            shutil.rmtree(dst)
        subprocess.check_call(["cp", "-a", "--reflink=always", src, dst])
        removed = 0
        for rel_top, cat, _ in prunable_files:
            target = os.path.join(dst, rel_top)
            if os.path.lexists(target):
                os.unlink(target)
                removed += 1
        # Remove empty directories bottom-up inside libexec/darling (preserve top-level mount points).
        preserve_empty = {
            "Volumes", "Volumes/SystemRoot", "proc", "private/tmp",
            "private/var/tmp", "var/run", "var/root", "Library/Preferences",
        }
        dst_droot = os.path.join(dst, "libexec", "darling")
        for dirpath, dirnames, filenames in os.walk(dst_droot, topdown=False):
            drel = os.path.relpath(dirpath, dst_droot)
            if drel == "." or drel in preserve_empty:
                continue
            try:
                if not os.listdir(dirpath):
                    os.rmdir(dirpath)
            except OSError:
                pass
        print(f"Pruned {removed} entries from {dst}")
    else:
        print("\n(dry-run: pass --apply to materialize opt/darling-slim)")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
