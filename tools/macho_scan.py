#!/usr/bin/env python3
"""macho_scan.py - static Mach-O dependency analyzer for DarlingOffice.

Recursively scans a macOS .app bundle (or a directory / single Mach-O file),
parses every Mach-O slice without external tools, and reports:

  * architectures present in each file (fat or thin) and the minimum OS version
    (LC_BUILD_VERSION / LC_VERSION_MIN_*), platform and SDK;
  * dynamic library dependencies, with their load kind:
    strong (LC_LOAD_DYLIB), weak (LC_LOAD_WEAK_DYLIB), re-export
    (LC_REEXPORT_DYLIB), lazy (LC_LAZY_LOAD_DYLIB), upward
    (LC_LOAD_UPWARD_DYLIB), plus LC_ID_DYLIB and LC_RPATH;
  * undefined (imported) symbols, split into strong references and weak
    references (N_WEAK_REF), with the dylib ordinal they are bound to;
  * exported symbols (from the dyld export trie, falling back to the symbol
    table), distinguishing regular, weak-definition and re-exported symbols;
  * a comparison of every system library import against the symbols exported
    by an installed Darling tree (following LC_REEXPORT_DYLIB chains);
  * bundle-internal libraries (@rpath / @loader_path / @executable_path) are
    matched against LC_ID_DYLIB of the scanned files instead of Darling.

Outputs JSON (--json) and TSV (--tsv, and optionally --tsv-libraries).
Only reads Mach-O metadata (headers, load commands, symbol/export tables); it
never disassembles code.

Usage:
  macho_scan.py APP_OR_FILE [--arch all|x86_64|arm64|i386|...] [--arch-list x86_64,arm64]
               [--darling-root DIR] [--json OUT.json] [--tsv OUT.tsv]
               [--tsv-libraries OUT.tsv] [--quiet]

Default Darling root: <prefix>/libexec/darling of the `darling` launcher on
PATH, then /opt/darling/libexec/darling, then
<repo>/opt/darling/libexec/darling (this checkout).
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import re
import struct
import sys
from collections import OrderedDict, defaultdict

SCHEMA = "darlingoffice.macho_scan/1"
TOOL_VERSION = "1.0.0"

# ---------------------------------------------------------------------------
# Mach-O constants
# ---------------------------------------------------------------------------
MH_MAGIC = 0xFEEDFACE
MH_CIGAM = 0xCEFAEDFE
MH_MAGIC_64 = 0xFEEDFACF
MH_CIGAM_64 = 0xCFFAEDFE
FAT_MAGIC = 0xCAFEBABE
FAT_CIGAM = 0xBEBAFECA
FAT_MAGIC_64 = 0xCAFEBABF
FAT_CIGAM_64 = 0xBFBAFECA

LC_REQ_DYLD = 0x80000000
LC_SEGMENT = 0x1
LC_SYMTAB = 0x2
LC_DYSYMTAB = 0xB
LC_LOAD_DYLIB = 0xC
LC_ID_DYLIB = 0xD
LC_LOAD_WEAK_DYLIB = 0x18 | LC_REQ_DYLD
LC_REEXPORT_DYLIB = 0x1F | LC_REQ_DYLD
LC_LAZY_LOAD_DYLIB = 0x20
LC_LOAD_UPWARD_DYLIB = 0x23 | LC_REQ_DYLD
LC_VERSION_MIN_MACOSX = 0x24
LC_VERSION_MIN_IPHONEOS = 0x25
LC_VERSION_MIN_TVOS = 0x2F
LC_VERSION_MIN_WATCHOS = 0x30
LC_BUILD_VERSION = 0x32
LC_RPATH = 0x1C | LC_REQ_DYLD
LC_DYLD_INFO = 0x22
LC_DYLD_INFO_ONLY = 0x22 | LC_REQ_DYLD
LC_DYLD_EXPORTS_TRIE = 0x33 | LC_REQ_DYLD

DYLIB_LOAD_CMDS = {
    LC_LOAD_DYLIB: "strong",
    LC_LOAD_WEAK_DYLIB: "weak",
    LC_REEXPORT_DYLIB: "reexport",
    LC_LAZY_LOAD_DYLIB: "lazy",
    LC_LOAD_UPWARD_DYLIB: "upward",
}

N_STAB = 0xE0
N_TYPE = 0x0E
N_UNDF = 0x0
N_ABS = 0x2
N_INDR = 0xA
N_SECT = 0xE
N_EXT = 0x01
N_WEAK_REF = 0x0040
N_WEAK_DEF = 0x0080

EXPORT_SYMBOL_FLAGS_KIND_MASK = 0x03
EXPORT_SYMBOL_FLAGS_WEAK_DEFINITION = 0x04
EXPORT_SYMBOL_FLAGS_REEXPORT = 0x08
EXPORT_SYMBOL_FLAGS_STUB_AND_RESOLVER = 0x10

CPU_TYPE_X86 = 7
CPU_TYPE_X86_64 = 0x01000007
CPU_TYPE_ARM = 12
CPU_TYPE_ARM64 = 0x0100000C
CPU_TYPE_ARM64_32 = 0x0200000C
CPU_TYPE_POWERPC = 18
CPU_TYPE_POWERPC64 = 0x01000012

CPU_NAMES = {
    CPU_TYPE_X86: "i386",
    CPU_TYPE_X86_64: "x86_64",
    CPU_TYPE_ARM: "arm",
    CPU_TYPE_ARM64: "arm64",
    CPU_TYPE_ARM64_32: "arm64_32",
    CPU_TYPE_POWERPC: "ppc",
    CPU_TYPE_POWERPC64: "ppc64",
}

SUBTYPE_NAMES = {
    CPU_TYPE_X86: {3: "i386", 4: "i486", 5: "i586", 8: "pentium3", 9: "pentium_m", 10: "pentium4"},
    CPU_TYPE_X86_64: {3: "x86_64", 8: "x86_64h"},
    CPU_TYPE_ARM: {
        0: "arm", 5: "armv4t", 6: "armv6", 7: "armv5tej", 8: "xscale", 9: "armv7",
        10: "armv7f", 11: "armv7s", 12: "armv7k", 13: "armv8", 14: "armv6m",
        15: "armv7m", 16: "armv7em",
    },
    CPU_TYPE_ARM64: {0: "arm64", 1: "arm64v8", 2: "arm64e"},
    CPU_TYPE_ARM64_32: {1: "arm64_32"},
    CPU_TYPE_POWERPC: {0: "ppc", 1: "ppc601", 2: "ppc602", 3: "ppc603", 4: "ppc603e",
                       5: "ppc603ev", 6: "ppc604", 7: "ppc604e", 9: "ppc750",
                       10: "ppc7400", 11: "ppc7450", 100: "ppc970"},
    CPU_TYPE_POWERPC64: {0: "ppc64", 100: "ppc970-64"},
}

FILETYPE_NAMES = {
    1: "MH_OBJECT", 2: "MH_EXECUTE", 3: "MH_FVMLIB", 4: "MH_CORE", 5: "MH_PRELOAD",
    6: "MH_DYLIB", 7: "MH_DYLINKER", 8: "MH_BUNDLE", 9: "MH_DYLIB_STUB",
    10: "MH_DSYM", 11: "MH_KEXT_BUNDLE", 12: "MH_FILESET",
}

PLATFORM_NAMES = {
    1: "macOS", 2: "iOS", 3: "tvOS", 4: "watchOS", 5: "bridgeOS", 6: "macCatalyst",
    7: "iOSSimulator", 8: "tvOSSimulator", 9: "watchOSSimulator", 10: "driverKit",
    11: "visionOS", 12: "visionOSSimulator",
}

ARCH_ALIASES = {
    "i386": "i386", "x86": "i386", "x86_64": "x86_64", "x86_64h": "x86_64",
    "arm64": "arm64", "arm64e": "arm64", "arm64_32": "arm64_32",
    "armv7": "armv7", "armv7s": "armv7s", "armv6": "armv6",
    "ppc": "ppc", "ppc64": "ppc64",
}


class MachOError(Exception):
    pass


# ---------------------------------------------------------------------------
# Low-level readers
# ---------------------------------------------------------------------------
def _read_cstr(data: bytes, off: int, limit: int | None = None) -> str:
    if off < 0 or off >= len(data):
        return ""
    end = data.find(b"\0", off, limit if limit is not None else len(data))
    if end < 0:
        end = len(data)
    return data[off:end].decode("utf-8", "replace")


def _read_uleb(data: bytes, off: int, end: int | None = None) -> tuple[int, int]:
    if end is None:
        end = len(data)
    result = 0
    shift = 0
    while off < end:
        b = data[off]
        off += 1
        result |= (b & 0x7F) << shift
        if not (b & 0x80):
            return result, off
        shift += 7
        if shift > 63:
            raise MachOError("uleb128 overflow")
    raise MachOError("truncated uleb128")


def decode_version(v: int) -> str:
    major = (v >> 16) & 0xFFFF
    minor = (v >> 8) & 0xFF
    patch = v & 0xFF
    return f"{major}.{minor}.{patch}"


def arch_name(cputype: int, cpusubtype: int) -> str:
    cputype &= 0xFFFFFFFF
    subtype = cpusubtype & 0x00FFFFFF
    names = SUBTYPE_NAMES.get(cputype)
    if names and subtype in names:
        return names[subtype]
    return CPU_NAMES.get(cputype, f"cpu_{cputype:#x}")


def _is_macho_magic(head: bytes) -> bool:
    if len(head) < 4:
        return False
    magic_le = struct.unpack("<I", head[:4])[0]
    magic_be = struct.unpack(">I", head[:4])[0]
    if magic_le in (MH_MAGIC, MH_MAGIC_64, MH_CIGAM, MH_CIGAM_64):
        return True
    if magic_be in (MH_MAGIC, MH_MAGIC_64, MH_CIGAM, MH_CIGAM_64):
        return True
    if magic_be in (FAT_MAGIC, FAT_MAGIC_64):
        if len(head) >= 8:
            n = struct.unpack(">I", head[4:8])[0]
            return 0 < n < 64
    if magic_le in (FAT_MAGIC, FAT_MAGIC_64, FAT_CIGAM, FAT_CIGAM_64):
        if len(head) >= 8:
            n = struct.unpack("<I", head[4:8])[0]
            return 0 < n < 64
    return False


def _parse_fat_slices(data: bytes):
    """Return list of (offset, size, cputype, cpusubtype, arch_str)."""
    if len(data) < 8:
        raise MachOError("truncated fat header")
    magic_be = struct.unpack(">I", data[:4])[0]
    if magic_be in (FAT_MAGIC, FAT_MAGIC_64):
        endian = ">"
    else:
        endian = "<"
    magic = struct.unpack(endian + "I", data[:4])[0]
    is64 = magic in (FAT_MAGIC_64, FAT_CIGAM_64)
    nfat = struct.unpack(endian + "I", data[4:8])[0]
    if nfat == 0 or nfat > 64:
        raise MachOError(f"implausible fat arch count {nfat}")
    out = []
    off = 8
    for _ in range(nfat):
        if is64:
            if off + 32 > len(data):
                raise MachOError("truncated fat_arch_64")
            cputype, cpusub, offset, size, _align, _res = struct.unpack(
                endian + "iiQQII", data[off:off + 32])
            off += 32
        else:
            if off + 20 > len(data):
                raise MachOError("truncated fat_arch")
            cputype, cpusub, offset, size, _align = struct.unpack(
                endian + "iiIII", data[off:off + 20])
            off += 20
        out.append((offset, size, cputype & 0xFFFFFFFF, cpusub & 0xFFFFFFFF,
                    arch_name(cputype, cpusub)))
    return out


# ---------------------------------------------------------------------------
# Export trie
# ---------------------------------------------------------------------------
def parse_export_trie(trie: bytes) -> list[dict]:
    exports = []
    if not trie:
        return exports
    visited = set()

    def walk(node_off: int, prefix: str, depth: int):
        if node_off in visited or depth > 128 or node_off >= len(trie):
            return
        visited.add(node_off)
        off = node_off
        try:
            term_size, off = _read_uleb(trie, off)
        except MachOError:
            return
        term_end = off + term_size
        if term_size:
            try:
                flags, p = _read_uleb(trie, off, term_end)
                entry = {"symbol": prefix, "flags": flags}
                kind = flags & EXPORT_SYMBOL_FLAGS_KIND_MASK
                entry["kind"] = {0: "regular", 1: "thread_local", 2: "absolute"}.get(kind, "regular")
                entry["weak_def"] = bool(flags & EXPORT_SYMBOL_FLAGS_WEAK_DEFINITION)
                if flags & EXPORT_SYMBOL_FLAGS_REEXPORT:
                    ordinal, p = _read_uleb(trie, p, term_end)
                    imported = _read_cstr(trie, p, term_end)
                    entry["kind"] = "reexport"
                    entry["reexport_ordinal"] = ordinal
                    entry["reexport_name"] = imported or prefix
                elif flags & EXPORT_SYMBOL_FLAGS_STUB_AND_RESOLVER:
                    stub, p = _read_uleb(trie, p, term_end)
                    resolver, p = _read_uleb(trie, p, term_end)
                    entry["stub_offset"] = stub
                    entry["resolver_offset"] = resolver
                else:
                    addr, p = _read_uleb(trie, p, term_end)
                    entry["address"] = addr
                exports.append(entry)
            except MachOError:
                pass
        off = term_end
        if off >= len(trie):
            return
        nchildren = trie[off]
        off += 1
        for _ in range(nchildren):
            if off >= len(trie):
                return
            end = trie.find(b"\0", off)
            if end < 0:
                return
            edge = trie[off:end].decode("utf-8", "replace")
            off = end + 1
            try:
                child_off, off = _read_uleb(trie, off)
            except MachOError:
                return
            walk(child_off, prefix + edge, depth + 1)

    walk(0, "", 0)
    return exports


# ---------------------------------------------------------------------------
# Slice parser
# ---------------------------------------------------------------------------
def parse_slice(data: bytes, path: str, rel_path: str = "") -> dict:
    if len(data) < 28:
        raise MachOError("truncated Mach-O header")
    magic_le = struct.unpack("<I", data[:4])[0]
    magic_be = struct.unpack(">I", data[:4])[0]
    if magic_le == MH_MAGIC_64:
        endian, is64 = "<", True
    elif magic_le == MH_MAGIC:
        endian, is64 = "<", False
    elif magic_be == MH_MAGIC_64:
        endian, is64 = ">", True
    elif magic_be == MH_MAGIC:
        endian, is64 = ">", False
    else:
        raise MachOError(f"not a Mach-O slice (magic {magic_le:#x})")

    hdr_fmt = endian + ("IiiIIIII" if is64 else "IiiIIII")
    hdr_size = 32 if is64 else 28
    if len(data) < hdr_size:
        raise MachOError("truncated Mach-O header")
    (magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags) = struct.unpack(
        hdr_fmt, data[:hdr_size])[:7]
    cputype &= 0xFFFFFFFF
    cpusubtype &= 0xFFFFFFFF

    info = {
        "path": path,
        "relative_path": rel_path,
        "arch": arch_name(cputype, cpusubtype),
        "cputype": cputype,
        "cpusubtype": cpusubtype,
        "filetype": filetype,
        "filetype_name": FILETYPE_NAMES.get(filetype, f"MH_{filetype}"),
        "magic": f"{magic:#x}",
        "endianness": "little" if endian == "<" else "big",
        "bits": 64 if is64 else 32,
        "flags": flags,
        "install_name": "",
        "platform": None,
        "min_os": None,
        "sdk": None,
        "dylibs": [],
        "rpaths": [],
        "imports": [],
        "exports": [],
        "has_export_trie": False,
        "error": None,
    }

    off = hdr_size
    end_cmds = min(len(data), hdr_size + sizeofcmds)
    symtab = None
    export_off = export_size = None
    dylib_cmds = []  # (ordinal, install_name, load_type)

    for _ in range(ncmds):
        if off + 8 > end_cmds:
            info["error"] = "truncated load commands"
            break
        cmd, cmdsize = struct.unpack(endian + "II", data[off:off + 8])
        if cmdsize < 8 or off + cmdsize > len(data):
            info["error"] = f"bad load command size {cmdsize} for cmd {cmd:#x}"
            break
        if cmd in DYLIB_LOAD_CMDS:
            if cmdsize >= 24:
                name_off = struct.unpack(endian + "I", data[off + 8:off + 12])[0]
                name = _read_cstr(data, off + name_off, off + cmdsize)
                ordinal = len(dylib_cmds) + 1
                dylib_cmds.append((ordinal, name, DYLIB_LOAD_CMDS[cmd]))
                info["dylibs"].append({
                    "install_name": name,
                    "load_type": DYLIB_LOAD_CMDS[cmd],
                    "ordinal": ordinal,
                })
        elif cmd == LC_ID_DYLIB:
            if cmdsize >= 24:
                name_off = struct.unpack(endian + "I", data[off + 8:off + 12])[0]
                info["install_name"] = _read_cstr(data, off + name_off, off + cmdsize)
        elif cmd == LC_RPATH:
            if cmdsize >= 12:
                name_off = struct.unpack(endian + "I", data[off + 8:off + 12])[0]
                info["rpaths"].append(_read_cstr(data, off + name_off, off + cmdsize))
        elif cmd == LC_SYMTAB:
            if cmdsize >= 24:
                symoff, nsyms, stroff, strsize = struct.unpack(
                    endian + "IIII", data[off + 8:off + 24])
                symtab = (symoff, nsyms, stroff, strsize)
        elif cmd in (LC_DYLD_INFO, LC_DYLD_INFO_ONLY):
            if cmdsize >= 48:
                vals = struct.unpack(endian + "10I", data[off + 8:off + 48])
                export_off, export_size = vals[8], vals[9]
        elif cmd == LC_DYLD_EXPORTS_TRIE:
            if cmdsize >= 16:
                export_off, export_size = struct.unpack(endian + "II", data[off + 8:off + 16])
        elif cmd == LC_BUILD_VERSION:
            if cmdsize >= 24:
                plat, minos, sdk, _ntools = struct.unpack(
                    endian + "IIII", data[off + 8:off + 24])
                info["platform"] = PLATFORM_NAMES.get(plat, f"platform_{plat}")
                info["min_os"] = decode_version(minos)
                info["sdk"] = decode_version(sdk)
        elif cmd in (LC_VERSION_MIN_MACOSX, LC_VERSION_MIN_IPHONEOS,
                     LC_VERSION_MIN_TVOS, LC_VERSION_MIN_WATCHOS):
            if cmdsize >= 16:
                version, sdk = struct.unpack(endian + "II", data[off + 8:off + 16])
                plat = {
                    LC_VERSION_MIN_MACOSX: "macOS",
                    LC_VERSION_MIN_IPHONEOS: "iOS",
                    LC_VERSION_MIN_TVOS: "tvOS",
                    LC_VERSION_MIN_WATCHOS: "watchOS",
                }[cmd]
                if info["platform"] is None:
                    info["platform"] = plat
                    info["min_os"] = decode_version(version)
                    info["sdk"] = decode_version(sdk)
        off += cmdsize

    def lib_name_for_ordinal(ordinal: int) -> str:
        if ordinal == 0:
            return "@unbound"
        if ordinal == 0xFE:
            return "@dynamic_lookup"
        if ordinal == 0xFF:
            return "@executable"
        if 1 <= ordinal <= len(dylib_cmds):
            return dylib_cmds[ordinal - 1][1]
        return f"@ordinal_{ordinal}"

    # Symbol table: imports (undefined external) and fallback exports.
    symtab_exports = []
    if symtab:
        symoff, nsyms, stroff, strsize = symtab
        nlist_size = 16 if is64 else 12
        if symoff + nsyms * nlist_size <= len(data) and stroff + strsize <= len(data):
            strtab = data[stroff:stroff + strsize]
            for i in range(nsyms):
                p = symoff + i * nlist_size
                if is64:
                    n_strx, n_type, n_sect, n_desc, n_value = struct.unpack(
                        endian + "IBBHQ", data[p:p + 16])
                else:
                    n_strx, n_type, n_sect, n_desc, n_value = struct.unpack(
                        endian + "IBBHI", data[p:p + 12])
                if n_type & N_STAB:
                    continue
                if n_strx >= len(strtab):
                    continue
                end = strtab.find(b"\0", n_strx)
                if end < 0:
                    end = len(strtab)
                name = strtab[n_strx:end].decode("utf-8", "replace")
                if not name:
                    continue
                sym_type = n_type & N_TYPE
                is_ext = bool(n_type & N_EXT)
                if sym_type == N_UNDF and is_ext:
                    ordinal = (n_desc >> 8) & 0xFF
                    weak = bool(n_desc & N_WEAK_REF)
                    info["imports"].append({
                        "symbol": name,
                        "weak": weak,
                        "ref_kind": "weak" if weak else "strong",
                        "ordinal": ordinal,
                        "library": lib_name_for_ordinal(ordinal),
                    })
                elif is_ext and sym_type in (N_SECT, N_ABS, N_INDR):
                    symtab_exports.append({
                        "symbol": name,
                        "kind": "weak_definition" if (n_desc & N_WEAK_DEF) else "regular",
                        "weak_def": bool(n_desc & N_WEAK_DEF),
                    })
        else:
            info["error"] = "symbol table out of bounds"

    # Export trie is authoritative for dynamic exports.
    trie_exports = []
    if export_off is not None and export_size and export_off + export_size <= len(data):
        info["has_export_trie"] = True
        try:
            trie_exports = parse_export_trie(data[export_off:export_off + export_size])
        except Exception as e:  # malformed trie: fall back below
            info["error"] = f"export trie: {e}"

    exports = []
    if trie_exports:
        for e in trie_exports:
            entry = {
                "symbol": e["symbol"],
                "kind": e["kind"],
                "weak_def": e.get("weak_def", False),
            }
            if e["kind"] == "reexport":
                entry["reexport_ordinal"] = e.get("reexport_ordinal", 0)
                entry["reexport_library"] = lib_name_for_ordinal(e.get("reexport_ordinal", 0))
                entry["reexport_name"] = e.get("reexport_name", e["symbol"])
            exports.append(entry)
    else:
        # Deduplicate by symbol name, preferring weak_definition info.
        seen = {}
        for e in symtab_exports:
            prev = seen.get(e["symbol"])
            if prev is None or e["weak_def"]:
                seen[e["symbol"]] = e
        exports = list(seen.values())
    # Deduplicate trie exports by name (keep first).
    dedup = OrderedDict()
    for e in exports:
        dedup.setdefault(e["symbol"], e)
    info["exports"] = list(dedup.values())
    return info


def parse_macho_file(path: str, rel_path: str = "", arch_filter: set[str] | None = None):
    """Return (slices, error). slices is a list of parsed slice dicts."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 8:
        return [], "file too small"
    magic_be = struct.unpack(">I", data[:4])[0]
    magic_le = struct.unpack("<I", data[:4])[0]
    slices = []
    if magic_be in (FAT_MAGIC, FAT_MAGIC_64) or magic_le in (FAT_CIGAM, FAT_CIGAM_64):
        try:
            fat = _parse_fat_slices(data)
        except MachOError as e:
            return [], str(e)
        for (offset, size, cputype, cpusub, aname) in fat:
            if arch_filter and aname not in arch_filter:
                continue
            if offset + size > len(data):
                slices.append({"path": path, "relative_path": rel_path, "arch": aname,
                               "error": "slice out of bounds", "cputype": cputype,
                               "cpusubtype": cpusub, "filetype": 0, "filetype_name": "",
                               "install_name": "", "platform": None, "min_os": None,
                               "sdk": None, "dylibs": [], "rpaths": [], "imports": [],
                               "exports": [], "has_export_trie": False, "flags": 0,
                               "magic": "", "endianness": "", "bits": 64})
                continue
            try:
                s = parse_slice(data[offset:offset + size], path, rel_path)
                s["fat_offset"] = offset
                s["fat_size"] = size
                slices.append(s)
            except MachOError as e:
                slices.append({"path": path, "relative_path": rel_path, "arch": aname,
                               "error": str(e), "cputype": cputype, "cpusubtype": cpusub,
                               "filetype": 0, "filetype_name": "", "install_name": "",
                               "platform": None, "min_os": None, "sdk": None,
                               "dylibs": [], "rpaths": [], "imports": [], "exports": [],
                               "has_export_trie": False, "flags": 0, "magic": "",
                               "endianness": "", "bits": 64})
    else:
        try:
            s = parse_slice(data, path, rel_path)
        except MachOError as e:
            return [], str(e)
        if arch_filter and s["arch"] not in arch_filter:
            return [], None
        slices.append(s)
    return slices, None


# ---------------------------------------------------------------------------
# Darling export index
# ---------------------------------------------------------------------------
class DarlingIndex:
    def __init__(self, root: str):
        self.root = root
        self._file_cache: dict[tuple[str, str], dict | None] = {}
        self._exports_cache: dict[tuple[str, str], dict | None] = {}
        self._resolved_cache: dict[str, str | None] = {}

    def resolve_path(self, install_name: str) -> str | None:
        if install_name in self._resolved_cache:
            return self._resolved_cache[install_name]
        path = None
        if install_name.startswith("/"):
            candidates = [self.root + install_name]
            m = re.match(
                r"^/System/Library/(?:Private)?Frameworks/([^/]+)\.framework/(?:Versions/[^/]+/)?([^/]+)$",
                install_name)
            if m:
                fw, name = m.group(1), m.group(2)
                base = install_name.rsplit("/Versions/", 1)[0].rsplit("/" + name, 1)[0]
                if not base.endswith(".framework"):
                    base = f"/System/Library/Frameworks/{fw}.framework"
                    if "/PrivateFrameworks/" in install_name:
                        base = f"/System/Library/PrivateFrameworks/{fw}.framework"
                candidates += [
                    f"{self.root}{base}/{name}",
                    f"{self.root}{base}/Versions/A/{name}",
                    f"{self.root}{base}/Versions/C/{name}",
                    f"{self.root}{base}/Versions/B/{name}",
                ]
            for c in candidates:
                if os.path.isfile(c):
                    path = os.path.realpath(c)
                    break
        self._resolved_cache[install_name] = path
        return path

    def _load(self, path: str, arch: str) -> dict | None:
        key = (path, arch)
        if key in self._file_cache:
            return self._file_cache[key]
        result = None
        try:
            slices, _err = parse_macho_file(path, "", {arch})
            if slices:
                result = slices[0]
        except Exception:
            result = None
        self._file_cache[key] = result
        return result

    def exports(self, install_name: str, arch: str, _stack=None) -> dict | None:
        """Return {symbol: {"origin": path, "kind": ..., "via": [...]}} or None."""
        key = (install_name, arch)
        if _stack is None and key in self._exports_cache:
            return self._exports_cache[key]
        if _stack is None:
            _stack = []
        if install_name in _stack:
            return {}
        path = self.resolve_path(install_name)
        if not path:
            if _stack == []:
                self._exports_cache[key] = None
            return None
        sl = self._load(path, arch)
        if not sl:
            if _stack == []:
                self._exports_cache[key] = None
            return None
        out: dict[str, dict] = {}
        for e in sl.get("exports", []):
            sym = e["symbol"]
            entry = {"origin": path, "kind": e.get("kind", "regular"),
                     "via": list(_stack) + [install_name]}
            if e.get("kind") == "reexport":
                target_lib = e.get("reexport_library")
                entry["reexport_library"] = target_lib
                # Resolve re-exported symbol from the target library if possible.
                if target_lib and not target_lib.startswith("@"):
                    target_ex = self.exports(target_lib, arch, _stack + [install_name])
                    imported_name = e.get("reexport_name", sym)
                    if target_ex and imported_name in target_ex:
                        te = target_ex[imported_name]
                        via = [install_name] + te.get("via", [target_lib])
                        if len(via) > 1 and via[1] == install_name:
                            via = via[1:]
                        out[sym] = {"origin": te.get("origin", path),
                                    "kind": te.get("kind", "regular"),
                                    "via": via,
                                    "reexport_library": target_lib}
                        continue
            out.setdefault(sym, entry)
        # Follow LC_REEXPORT_DYLIB load commands.
        for d in sl.get("dylibs", []):
            if d["load_type"] != "reexport":
                continue
            target = d["install_name"]
            if target.startswith("@"):
                continue
            sub = self.exports(target, arch, _stack + [install_name])
            if not sub:
                continue
            for sym, e in sub.items():
                if sym not in out:
                    via = e.get("via", [target])
                    if not via or via[0] != install_name:
                        via = [install_name] + via
                    out[sym] = {"origin": e.get("origin", path),
                                "kind": e.get("kind", "regular"),
                                "via": via}
        if _stack == []:
            self._exports_cache[key] = out
        return out


def default_darling_root() -> str:
    import shutil
    launcher = shutil.which("darling")
    if launcher:
        root = os.path.join(os.path.dirname(os.path.dirname(os.path.realpath(launcher))),
                            "libexec", "darling")
        if os.path.isdir(root):
            return root
    here = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))
    for cand in ("/opt/darling/libexec/darling",
                 os.path.join(here, "opt", "darling", "libexec", "darling")):
        if os.path.isdir(cand):
            return cand
    return "/opt/darling/libexec/darling"


# ---------------------------------------------------------------------------
# Analysis
# ---------------------------------------------------------------------------
SYSTEM_PREFIXES = ("/System/", "/usr/lib/", "/usr/local/lib/")


def is_system_library(name: str) -> bool:
    return name.startswith(SYSTEM_PREFIXES)


def collect_macho_files(target: str, arch_filter: set[str] | None):
    files = []
    errors = []
    if os.path.isfile(target):
        candidates = [(target, os.path.basename(target))]
    else:
        candidates = []
        for root, dirs, names in os.walk(target):
            dirs.sort()
            for n in sorted(names):
                p = os.path.join(root, n)
                if os.path.islink(p) or not os.path.isfile(p):
                    continue
                candidates.append((p, os.path.relpath(p, target)))
    for p, rel in candidates:
        try:
            with open(p, "rb") as f:
                head = f.read(64)
        except OSError as e:
            errors.append({"path": rel, "error": f"unreadable: {e}"})
            continue
        if not _is_macho_magic(head):
            continue
        slices, err = parse_macho_file(p, rel, arch_filter)
        if err:
            errors.append({"path": rel, "error": err})
            continue
        for s in slices:
            if s.get("error"):
                errors.append({"path": rel, "arch": s.get("arch"), "error": s["error"]})
            files.append(s)
    return files, errors


def analyze(target: str, arch_filter: set[str] | None, darling_root: str | None) -> dict:
    root = darling_root or default_darling_root()
    index = DarlingIndex(root) if root else None
    slices, errors = collect_macho_files(target, arch_filter)
    slice_errors = list(errors)
    # Rebuild clean error list (per-slice errors were already appended by caller).
    errors = [e for e in slice_errors if e]

    # Map bundle library install names (LC_ID_DYLIB) to (file, slice) for @rpath deps.
    bundle_ids: dict[str, dict] = {}
    for s in slices:
        if s.get("install_name"):
            bundle_ids.setdefault(s["install_name"], s)
            base = os.path.basename(s["install_name"])
            bundle_ids.setdefault(base, s)

    # Resolve imports against Darling (system) or bundle (internal).
    # Aggregate library usage.
    lib_users: dict[str, set[str]] = defaultdict(set)
    lib_imports: dict[str, dict[str, dict]] = defaultdict(dict)
    # key: library -> symbol -> {weak_all: bool, strong_any: bool, users: set, archs: set}
    lib_meta: dict[str, dict] = {}
    file_arch_import_status: dict[tuple[str, str, str, str], str] = {}

    def resolve_bundle_lib(name: str, from_slice: dict):
        if name in bundle_ids:
            return bundle_ids[name]
        base = os.path.basename(name)
        if base in bundle_ids:
            return bundle_ids[base]
        # try relative to the importing file / @rpath / @loader_path
        if name.startswith("@loader_path/"):
            rel = name[len("@loader_path/"):]
            cand = os.path.normpath(os.path.join(os.path.dirname(from_slice["path"]), rel))
            for s in slices:
                if os.path.normpath(s["path"]) == cand:
                    return s
        return None

    # Precompute Darling exports per (library, arch).
    darling_cache: dict[tuple[str, str], dict | None] = {}
    darling_file_exists: dict[str, str | None] = {}

    def darling_lookup(lib: str, arch: str):
        key = (lib, arch)
        if key in darling_cache:
            return darling_cache[key]
        if lib not in darling_file_exists:
            darling_file_exists[lib] = index.resolve_path(lib) if index else None
        if not index or not darling_file_exists[lib]:
            darling_cache[key] = None
            return None
        ex = index.exports(lib, arch)
        darling_cache[key] = ex
        return ex

    for s in slices:
        rel = s.get("relative_path") or s.get("path")
        arch = s.get("arch", "?")
        for d in s.get("dylibs", []):
            lib = d["install_name"]
            lib_meta.setdefault(lib, {"load_types": set()})["load_types"].add(d["load_type"])
            lib_users[lib].add(rel)
            if not is_system_library(lib):
                continue
        # imports
        for imp in s.get("imports", []):
            lib = imp["library"]
            sym = imp["symbol"]
            weak = imp["weak"]
            lib_meta.setdefault(lib, {"load_types": set()})
            lib_users[lib].add(rel)
            entry = lib_imports[lib].get(sym)
            if entry is None:
                entry = {"weak_all": True, "strong_any": False, "users": set(), "archs": set()}
                lib_imports[lib][sym] = entry
            entry["weak_all"] = entry["weak_all"] and weak
            entry["strong_any"] = entry["strong_any"] or (not weak)
            entry["users"].add(rel)
            entry["archs"].add(arch)

    # Determine per-import status.
    for s in slices:
        rel = s.get("relative_path") or s.get("path")
        arch = s.get("arch", "?")
        for imp in s.get("imports", []):
            lib = imp["library"]
            sym = imp["symbol"]
            if is_system_library(lib):
                ex = darling_lookup(lib, arch)
                if ex is None:
                    status = "library_missing"
                elif sym in ex:
                    status = "ok"
                    imp["darling_origin"] = ex[sym].get("origin", "")
                    if ex[sym].get("via"):
                        imp["darling_via"] = ex[sym]["via"]
                else:
                    status = "symbol_missing"
            else:
                bs = resolve_bundle_lib(lib, s)
                if bs is None:
                    status = "bundle_unknown"
                else:
                    bex = {e["symbol"]: e for e in bs.get("exports", [])}
                    status = "ok" if sym in bex else "symbol_missing"
                    if sym in bex:
                        imp["bundle_origin"] = bs.get("relative_path", bs.get("path", ""))
            imp["status"] = status
            file_arch_import_status[(rel, arch, lib, sym)] = status

    # Aggregate library summaries.
    libraries = []
    all_libs = set(lib_users) | set(lib_imports)
    for lib in sorted(all_libs):
        if is_system_library(lib):
            category = "system"
        elif lib.startswith("@"):
            category = "special"
        else:
            category = "bundle_or_other"
        meta = lib_meta.get(lib, {"load_types": set()})
        summary = {
            "install_name": lib,
            "category": category,
            "load_types": sorted(meta.get("load_types", [])),
            "users": sorted(lib_users.get(lib, set())),
            "imports_total": 0,
            "satisfied": 0,
            "missing_strong": [],
            "missing_weak": [],
            "status": "unknown",
            "present": None,
            "darling_path": None,
            "darling_arch_available": None,
            "export_origins": [],
        }
        if category == "system":
            if index:
                if lib not in darling_file_exists:
                    darling_file_exists[lib] = index.resolve_path(lib)
                summary["darling_path"] = darling_file_exists.get(lib)
                if summary["darling_path"] is None:
                    summary["present"] = False
                    summary["status"] = "missing"
                else:
                    summary["present"] = True
        elif category == "special":
            summary["status"] = "special"
        else:
            bs = bundle_ids.get(lib) or bundle_ids.get(os.path.basename(lib))
            if bs is not None:
                summary["present"] = True
                summary["status"] = "bundle"
                summary["bundle_path"] = bs.get("relative_path") or bs.get("path")
            else:
                summary["status"] = "bundle_unknown"
        syms = lib_imports.get(lib, {})
        summary["imports_total"] = len(syms)
        origins = set()
        for sym, info in sorted(syms.items()):
            archs = sorted(info["archs"])
            # Evaluate per-arch: a symbol counts satisfied only if all archs that
            # import it have it; we report missing if any arch lacks it.
            missing_archs = []
            for arch in archs:
                if category == "system":
                    ex = darling_lookup(lib, arch)
                    if ex is None:
                        missing_archs.append(arch)
                    elif sym not in ex:
                        missing_archs.append(arch)
                    else:
                        if ex[sym].get("origin"):
                            origins.add(ex[sym]["origin"])
                elif category == "special":
                    missing_archs.append(arch)
                else:
                    # bundle: check file slice of matching arch
                    bs = bundle_ids.get(lib) or bundle_ids.get(os.path.basename(lib))
                    if bs is None:
                        missing_archs.append(arch)
                    else:
                        # only have one slice object per arch; compare its exports
                        if arch != bs.get("arch") or sym not in {e["symbol"] for e in bs.get("exports", [])}:
                            # look for same file other slice
                            found = None
                            for s2 in slices:
                                if s2.get("path") == bs.get("path") and s2.get("arch") == arch:
                                    found = s2
                                    break
                            if not found or sym not in {e["symbol"] for e in found.get("exports", [])}:
                                missing_archs.append(arch)
            if missing_archs:
                item = {
                    "symbol": sym,
                    "users": sorted(info["users"]),
                    "archs": missing_archs,
                }
                if info["strong_any"]:
                    summary["missing_strong"].append(item)
                else:
                    summary["missing_weak"].append(item)
            else:
                summary["satisfied"] += 1
        summary["export_origins"] = sorted(origins)
        # Arch availability for system library.
        if category == "special":
            pass
        elif category == "system" and index and summary.get("darling_path"):
            arches = set()
            for s in slices:
                arches.add(s.get("arch"))
            # check which archs are requested by imports
            needed_arches = set()
            for sym, info in syms.items():
                needed_arches |= info["archs"]
            available = {}
            for arch in sorted(needed_arches or arches):
                ex = index.exports(lib, arch)
                available[arch] = ex is not None
            summary["darling_arch_available"] = available
            if needed_arches and not any(available.values()):
                summary["status"] = "arch_missing"
            elif summary["missing_strong"] or summary["missing_weak"]:
                summary["status"] = "incomplete"
            else:
                summary["status"] = "ok"
        elif category == "system":
            summary["status"] = "missing"
        libraries.append(summary)

    # Sort libraries: missing first, then most missing strong, then name.
    def lib_sort_key(r):
        return (r["status"] == "ok", r["status"] == "bundle", r["status"] == "special",
                -len(r["missing_strong"]), -len(r["missing_weak"]), r["install_name"])
    libraries.sort(key=lib_sort_key)

    # Global summary.
    arch_count = defaultdict(int)
    for s in slices:
        arch_count[s.get("arch", "?")] += 1
    imports_total = sum(len(s.get("imports", [])) for s in slices)
    imports_ok = imports_missing_strong = imports_missing_weak = imports_unknown = 0
    for s in slices:
        for imp in s.get("imports", []):
            st = imp.get("status", "unknown")
            if st == "ok":
                imports_ok += 1
            elif st == "library_missing":
                if imp.get("weak"):
                    imports_missing_weak += 1
                else:
                    imports_missing_strong += 1
            elif st == "symbol_missing":
                if imp.get("weak"):
                    imports_missing_weak += 1
                else:
                    imports_missing_strong += 1
            else:
                imports_unknown += 1

    summary = {
        "files_scanned": len({s.get("path") for s in slices}),
        "macho_slices": len(slices),
        "architectures": dict(sorted(arch_count.items())),
        "libraries_total": len(libraries),
        "libraries_present": sum(1 for l in libraries if l["present"] is True),
        "libraries_missing": sum(1 for l in libraries if l["status"] == "missing"),
        "libraries_incomplete": sum(1 for l in libraries if l["status"] == "incomplete"),
        "libraries_ok": sum(1 for l in libraries if l["status"] == "ok"),
        "libraries_bundle": sum(1 for l in libraries if l["status"] == "bundle"),
        "libraries_bundle_unknown": sum(1 for l in libraries if l["status"] == "bundle_unknown"),
        "imports_total": imports_total,
        "imports_satisfied": imports_ok,
        "imports_missing_strong": imports_missing_strong,
        "imports_missing_weak": imports_missing_weak,
        "imports_unknown": imports_unknown,
        "errors": len(errors),
    }

    # Strip helper internal fields for output cleanliness.
    out_files = []
    for s in slices:
        fs = dict(s)
        fs.pop("fat_offset", None)
        fs.pop("fat_size", None)
        out_files.append(fs)

    return {
        "schema": SCHEMA,
        "tool": "macho_scan.py",
        "tool_version": TOOL_VERSION,
        "generated_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "target": os.path.abspath(target),
        "arch_filter": sorted(arch_filter) if arch_filter else ["all"],
        "darling_root": root,
        "summary": summary,
        "files": out_files,
        "libraries": libraries,
        "errors": errors,
    }


# ---------------------------------------------------------------------------
# TSV output
# ---------------------------------------------------------------------------
def _tsv_clean(v) -> str:
    s = "" if v is None else str(v)
    return s.replace("\t", " ").replace("\r", " ").replace("\n", " ")


def write_tsv(report: dict, path: str):
    cols = ["record", "file", "arch", "library", "symbol", "kind", "status", "detail"]
    with open(path, "w", encoding="utf-8") as f:
        f.write("\t".join(cols) + "\n")

        def row(*vals):
            f.write("\t".join(_tsv_clean(v) for v in vals) + "\n")

        for s in report["files"]:
            rel = s.get("relative_path") or s.get("path", "")
            arch = s.get("arch", "")
            row("file", rel, arch, s.get("install_name", ""), "", s.get("filetype_name", ""), "",
                f"min_os={s.get('min_os') or ''};sdk={s.get('sdk') or ''};"
                f"platform={s.get('platform') or ''};bits={s.get('bits')};"
                f"cputype={s.get('cputype')}")
            for d in s.get("dylibs", []):
                row("dylib", rel, arch, d["install_name"], "", d["load_type"], "",
                    f"ordinal={d.get('ordinal', '')}")
            for imp in s.get("imports", []):
                detail = f"ordinal={imp.get('ordinal', '')}"
                if imp.get("darling_origin"):
                    detail += f";origin={imp['darling_origin']}"
                if imp.get("darling_via"):
                    detail += f";via={'/'.join(imp['darling_via'])}"
                row("import", rel, arch, imp.get("library", ""), imp.get("symbol", ""),
                    imp.get("ref_kind", ""), imp.get("status", ""), detail)
            for e in s.get("exports", []):
                detail = ""
                if e.get("kind") == "reexport":
                    detail = f"reexport_library={e.get('reexport_library', '')};" \
                             f"reexport_name={e.get('reexport_name', '')}"
                row("export", rel, arch, s.get("install_name", ""), e["symbol"],
                    e.get("kind", ""), "", detail)
        for lib in report["libraries"]:
            detail = (f"imports={lib['imports_total']};satisfied={lib['satisfied']};"
                      f"missing_strong={len(lib['missing_strong'])};"
                      f"missing_weak={len(lib['missing_weak'])};"
                      f"users={len(lib['users'])};load_types={','.join(lib['load_types'])}")
            if lib.get("darling_path"):
                detail += f";darling_path={lib['darling_path']}"
            if lib.get("bundle_path"):
                detail += f";bundle_path={lib['bundle_path']}"
            row("library", "", "", lib["install_name"], "", lib["category"],
                lib["status"], detail)
            for item in lib["missing_strong"]:
                row("missing", ",".join(item["users"]), ",".join(item["archs"]),
                    lib["install_name"], item["symbol"], "strong", lib["status"],
                    f"users={len(item['users'])}")
            for item in lib["missing_weak"]:
                row("missing", ",".join(item["users"]), ",".join(item["archs"]),
                    lib["install_name"], item["symbol"], "weak", lib["status"],
                    f"users={len(item['users'])}")


def write_tsv_libraries(report: dict, path: str):
    cols = ["library", "category", "status", "present", "load_types", "users",
            "imports_total", "satisfied", "missing_strong", "missing_weak",
            "darling_path", "export_origins"]
    with open(path, "w", encoding="utf-8") as f:
        f.write("\t".join(cols) + "\n")
        for lib in report["libraries"]:
            vals = [
                lib["install_name"], lib["category"], lib["status"],
                "" if lib["present"] is None else ("yes" if lib["present"] else "no"),
                ",".join(lib["load_types"]), ",".join(lib["users"]),
                lib["imports_total"], lib["satisfied"],
                len(lib["missing_strong"]), len(lib["missing_weak"]),
                lib.get("darling_path") or "", ",".join(lib.get("export_origins", [])),
            ]
            f.write("\t".join(_tsv_clean(v) for v in vals) + "\n")


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Static Mach-O dependency analyzer with Darling export comparison.")
    ap.add_argument("target", help=".app bundle, directory or Mach-O file")
    ap.add_argument("--arch", default="all",
                    help="architecture slice to scan: all (default), x86_64, arm64, i386, ...")
    ap.add_argument("--arch-list", default=None,
                    help="comma-separated architecture list (overrides --arch)")
    ap.add_argument("--darling-root", default=None,
                    help="installed Darling tree (default: auto-detect)")
    ap.add_argument("--json", dest="json_path", default=None, help="write JSON report")
    ap.add_argument("--tsv", dest="tsv_path", default=None,
                    help="write detailed TSV report (file/dylib/import/export/library/missing rows)")
    ap.add_argument("--tsv-libraries", dest="tsv_libs", default=None,
                    help="write library-summary TSV report")
    ap.add_argument("--pretty", action="store_true", help="pretty-print JSON to stdout")
    ap.add_argument("--quiet", action="store_true", help="do not print the human summary")
    a = ap.parse_args(argv)

    if a.arch_list:
        archs = {ARCH_ALIASES.get(x.strip().lower(), x.strip().lower())
                 for x in a.arch_list.split(",") if x.strip()}
        arch_filter = archs or None
    elif a.arch.lower() == "all":
        arch_filter = None
    else:
        arch_filter = {ARCH_ALIASES.get(a.arch.lower(), a.arch.lower())}

    report = analyze(a.target, arch_filter, a.darling_root)

    if a.json_path:
        with open(a.json_path, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=1, ensure_ascii=False)
            f.write("\n")
    if a.tsv_path:
        write_tsv(report, a.tsv_path)
    if a.tsv_libs:
        write_tsv_libraries(report, a.tsv_libs)

    if not a.quiet:
        s = report["summary"]
        print(f"target: {report['target']}")
        print(f"darling root: {report['darling_root']}")
        print(f"Mach-O slices: {s['macho_slices']} from {s['files_scanned']} files; "
              f"architectures: {s['architectures']}")
        print(f"libraries: {s['libraries_total']} total, {s['libraries_present']} present in Darling, "
              f"{s['libraries_missing']} missing, {s['libraries_incomplete']} incomplete, "
              f"{s['libraries_ok']} fully satisfied, {s['libraries_bundle']} bundle")
        print(f"imports: {s['imports_total']} total, {s['imports_satisfied']} satisfied, "
              f"{s['imports_missing_strong']} missing strong, "
              f"{s['imports_missing_weak']} missing weak, {s['imports_unknown']} unknown")
        if s["errors"]:
            print(f"errors: {s['errors']}")
        for lib in report["libraries"]:
            if lib["status"] in ("ok",):
                continue
            if lib["category"] != "system" and lib["status"] == "bundle":
                continue
            ms, mw = len(lib["missing_strong"]), len(lib["missing_weak"])
            if lib["status"] == "bundle_unknown" and not ms and not mw:
                continue
            print(f"  [{lib['status']:13s}] {lib['install_name']} "
                  f"(users={len(lib['users'])}, imports={lib['imports_total']}, "
                  f"missing strong={ms}, weak={mw})")
            for item in lib["missing_strong"][:8]:
                print(f"      strong {item['symbol']}  ({item['users'][0]}"
                      + (f", +{len(item['users'])-1}" if len(item['users']) > 1 else "") + ")")
            for item in lib["missing_weak"][:4]:
                print(f"      weak   {item['symbol']}  ({item['users'][0]})")
    if a.json_path:
        return 0
    if not a.quiet:
        return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
