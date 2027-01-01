#!/usr/bin/env python3
"""macho_scan.py - static Mach-O dependency analyzer for MSOffice4Linux (M1).

Recursively scans a macOS .app bundle (or a directory / single Mach-O file),
parses every Mach-O slice without external tools, and reports:

  * architectures present in each file (fat or thin) and the minimum OS version
    (LC_BUILD_VERSION / LC_VERSION_MIN_*), platform and SDK;
  * dynamic library dependencies with their load kind (strong, weak, reexport,
    lazy, upward), LC_ID_DYLIB and LC_RPATH;
  * resolution of @rpath / @loader_path / @executable_path dependencies,
    including LC_RPATH inheritance along the load chain, and recursive
    dependency closure from the main executable;
  * undefined (imported) symbols split into strong and weak references
    (N_WEAK_REF, chained-fixups weak_import), with the dylib ordinal they are
    bound to and two-level / flat namespace classification;
  * imported symbols from LC_DYLD_CHAINED_FIXUPS imports tables (formats 1/2/3)
    merged with LC_SYMTAB undefined symbols;
  * exported symbols from LC_DYLD_EXPORTS_TRIE or LC_DYLD_INFO_ONLY's export
    trie (falling back to LC_SYMTAB), distinguishing regular, weak-definition
    and re-exported symbols;
  * Objective-C class / metaclass / ivar / protocol symbol classification and
    best-effort __objc_classlist parsing (names, superclass, metaclass);
  * comparison against an installed Darling tree, following LC_REEXPORT_DYLIB
    and trie re-exports, distinguishing missing libraries, missing symbols,
    missing architecture slices and parse errors (parse failures are never
    silently counted as zero missing);
  * per-file reachability from the main executable (startup dependency vs
    optional plugin/helper/nested app) and bundle Info.plist metadata;
  * JSON (--json) and TSV (--tsv, --tsv-libraries) output.

Only reads Mach-O metadata (headers, load commands, symbol/export tables,
chained fixups imports, ObjC class list metadata). It never disassembles code
and never modifies binaries.

Usage:
  macho_scan.py APP_OR_FILE [--arch all|x86_64|arm64|i386|...]
               [--arch-list x86_64,arm64] [--darling-root DIR]
               [--json OUT.json] [--tsv OUT.tsv] [--tsv-libraries OUT.tsv]
               [--pretty] [--quiet]
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import plistlib
import re
import struct
import sys
import zlib
from collections import OrderedDict, defaultdict, deque

SCHEMA = "darlingoffice.macho_scan/2"
TOOL_VERSION = "2.0.0"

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
LC_DYLD_CHAINED_FIXUPS = 0x34 | LC_REQ_DYLD
LC_SEGMENT_64 = 0x19
LC_MAIN = 0x28 | LC_REQ_DYLD

MH_TWOLEVEL = 0x80
MH_WEAK_DEFINES = 0x8000
MH_BINDS_TO_WEAK = 0x10000
MH_PIE = 0x200000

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
N_REF_TO_WEAK = 0x0080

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

CHAINED_IMPORT = 1
CHAINED_IMPORT_ADDEND = 2
CHAINED_IMPORT_ADDEND64 = 3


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
        end = limit if limit is not None else len(data)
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
# Objective-C helpers
# ---------------------------------------------------------------------------
OBJC_PREFIXES = (
    ("_OBJC_CLASS_$_", "class"),
    ("_OBJC_METACLASS_$_", "metaclass"),
    ("_OBJC_IVAR_$_", "ivar"),
    ("_OBJC_PROTOCOL_$_", "protocol"),
    ("_OBJC_CATEGORY_", "category"),
)


def classify_objc_symbol(symbol: str):
    for prefix, kind in OBJC_PREFIXES:
        if symbol.startswith(prefix):
            return kind, symbol[len(prefix):]
    return None, None


def _vm_to_fileoff(addr: int, segments: list[dict]) -> int | None:
    for seg in segments:
        start = seg.get("vmaddr", 0)
        filesize = seg.get("filesize", 0)
        if filesize and start <= addr < start + filesize:
            return seg.get("fileoff", 0) + (addr - start)
    return None


def _read_u64(data: bytes, off: int, endian: str) -> int:
    if off < 0 or off + 8 > len(data):
        raise MachOError("read out of bounds")
    return struct.unpack(endian + "Q", data[off:off + 8])[0]


def _read_ptr(data: bytes, off: int, is64: bool, endian: str) -> int:
    if is64:
        return _read_u64(data, off, endian)
    if off < 0 or off + 4 > len(data):
        raise MachOError("read out of bounds")
    return struct.unpack(endian + "I", data[off:off + 4])[0]


def _objc_name_at(data: bytes, addr: int, segments: list[dict], endian: str) -> str | None:
    if not addr:
        return None
    off = _vm_to_fileoff(addr, segments)
    if off is None or off >= len(data):
        return None
    end = data.find(b"\0", off, min(len(data), off + 512))
    if end < 0:
        end = min(len(data), off + 512)
    name = data[off:end].decode("utf-8", "replace")
    return name or None


def _class_name_from_class_ptr(data: bytes, class_addr: int, segments: list[dict],
                               is64: bool, endian: str, depth: int = 0) -> str | None:
    if not class_addr or depth > 4:
        return None
    off = _vm_to_fileoff(class_addr, segments)
    if off is None:
        return None
    ptr_size = 8 if is64 else 4
    data_off = off + 4 * ptr_size
    try:
        ro_addr = _read_ptr(data, data_off, is64, endian) & ~0x7
    except MachOError:
        return None
    ro_off = _vm_to_fileoff(ro_addr, segments)
    if ro_off is None:
        return None
    # class_ro_t: flags, instanceStart, instanceSize, reserved, ivarLayout, name, ...
    name_field = ro_off + 24 if is64 else ro_off + 16
    try:
        name_addr = _read_ptr(data, name_field, is64, endian)
    except MachOError:
        return None
    return _objc_name_at(data, name_addr, segments, endian)


def parse_objc_classlist(data: bytes, sections: list[dict], segments: list[dict],
                         is64: bool, endian: str, chained_fixups: bool) -> dict:
    """Best-effort parse of __DATA,__objc_classlist. Never guesses on failure."""
    result = {
        "classlist_present": False,
        "classlist_parsed": False,
        "classes": [],
        "errors": [],
        "unsupported": [],
    }
    cls_sections = [s for s in sections if s.get("sectname") in ("__objc_classlist", "__objc_nlclslist")]
    if not cls_sections:
        return result
    result["classlist_present"] = True
    if not is64:
        result["unsupported"].append("objc_classlist_32bit_unsupported")
        return result
    if chained_fixups:
        # Class list entries are chained-fixup rebase pointers; decoding them
        # needs the full chain walk. Do not guess: mark unsupported explicitly.
        result["unsupported"].append("objc_classlist_under_chained_fixups_not_decoded")
        return result
    try:
        for sec in cls_sections:
            off = sec.get("offset", 0)
            size = sec.get("size", 0)
            if off < 0 or size < 0 or off + size > len(data):
                result["errors"].append(f"{sec.get('sectname')}: section out of bounds")
                continue
            for p in range(off, off + size - 7, 8):
                try:
                    cls_addr = _read_u64(data, p, endian)
                except MachOError as e:
                    result["errors"].append(str(e))
                    break
                if not cls_addr:
                    continue
                cls_off = _vm_to_fileoff(cls_addr, segments)
                if cls_off is None:
                    result["errors"].append(f"class pointer {cls_addr:#x} not mapped")
                    continue
                try:
                    isa = _read_u64(data, cls_off, endian)
                    superclass = _read_u64(data, cls_off + 8, endian)
                except MachOError as e:
                    result["errors"].append(str(e))
                    continue
                name = _class_name_from_class_ptr(data, cls_addr, segments, is64, endian)
                if not name:
                    result["errors"].append(f"class at {cls_addr:#x}: name unreadable")
                    continue
                super_name = _class_name_from_class_ptr(data, superclass, segments, is64, endian)
                meta_name = _class_name_from_class_ptr(data, isa, segments, is64, endian)
                result["classes"].append({
                    "name": name,
                    "superclass": super_name,
                    "metaclass": meta_name,
                    "address": cls_addr,
                })
        if result["classes"] or not result["errors"]:
            result["classlist_parsed"] = True
    except Exception as e:  # noqa: BLE001
        result["errors"].append(f"objc_classlist: {e}")
    return result


# ---------------------------------------------------------------------------
# Chained fixups imports
# ---------------------------------------------------------------------------
def parse_chained_fixups_imports(data: bytes, dataoff: int, datasize: int,
                                 endian: str, lib_name_fn) -> tuple[list[dict], dict]:
    meta = {
        "present": True,
        "fixups_version": None,
        "starts_offset": None,
        "imports_offset": None,
        "symbols_offset": None,
        "imports_count": 0,
        "imports_format": None,
        "symbols_format": None,
        "imports_parsed": 0,
        "errors": [],
        "unsupported": [],
    }
    imports: list[dict] = []
    if dataoff < 0 or datasize < 28 or dataoff + datasize > len(data):
        meta["errors"].append("chained fixups header out of bounds")
        return imports, meta
    hdr = data[dataoff:dataoff + 28]
    # chained fixups headers are little-endian in practice on all supported hosts
    try:
        (fixups_version, starts_offset, imports_offset, symbols_offset,
         imports_count, imports_format, symbols_format) = struct.unpack(endian + "7I", hdr)
    except struct.error as e:
        meta["errors"].append(f"chained fixups header: {e}")
        return imports, meta
    meta.update({
        "fixups_version": fixups_version,
        "starts_offset": starts_offset,
        "imports_offset": imports_offset,
        "symbols_offset": symbols_offset,
        "imports_count": imports_count,
        "imports_format": imports_format,
        "symbols_format": symbols_format,
    })
    if fixups_version != 0:
        meta["unsupported"].append(f"chained_fixups_version_{fixups_version}")
    if imports_format not in (CHAINED_IMPORT, CHAINED_IMPORT_ADDEND, CHAINED_IMPORT_ADDEND64):
        meta["unsupported"].append(f"chained_imports_format_{imports_format}")
        return imports, meta
    if symbols_format not in (0, 1):
        meta["unsupported"].append(f"chained_symbols_format_{symbols_format}")
        return imports, meta
    if imports_offset >= datasize or symbols_offset >= datasize:
        meta["errors"].append("chained imports/symbols offset out of bounds")
        return imports, meta
    sym_blob = data[dataoff + symbols_offset:dataoff + datasize]
    if symbols_format == 1:
        try:
            sym_blob = zlib.decompress(sym_blob)
        except Exception as e:  # noqa: BLE001
            meta["errors"].append(f"chained symbols zlib: {e}")
            return imports, meta
    rec_size = {CHAINED_IMPORT: 4, CHAINED_IMPORT_ADDEND: 8, CHAINED_IMPORT_ADDEND64: 16}[imports_format]
    base = dataoff + imports_offset
    if base + imports_count * rec_size > dataoff + datasize:
        meta["errors"].append("chained imports table out of bounds")
        return imports, meta
    for i in range(imports_count):
        p = base + i * rec_size
        try:
            if imports_format == CHAINED_IMPORT:
                val = struct.unpack_from(endian + "I", data, p)[0]
                lib_ord = val & 0xFF
                weak = bool((val >> 8) & 1)
                name_off = (val >> 9) & 0x7FFFFF
                addend = None
            elif imports_format == CHAINED_IMPORT_ADDEND:
                val, addend = struct.unpack_from(endian + "Ii", data, p)
                lib_ord = val & 0xFF
                weak = bool((val >> 8) & 1)
                name_off = (val >> 9) & 0x7FFFFF
            else:
                val, addend = struct.unpack_from(endian + "Qq", data, p)
                lib_ord = val & 0xFFFF
                weak = bool((val >> 16) & 1)
                name_off = (val >> 32) & 0xFFFFFFFF
        except struct.error as e:
            meta["errors"].append(f"chained import {i}: {e}")
            break
        if name_off >= len(sym_blob):
            meta["errors"].append(f"chained import {i}: symbol name out of bounds")
            continue
        name = _read_cstr(sym_blob, name_off)
        if not name:
            meta["errors"].append(f"chained import {i}: empty symbol name")
            continue
        imports.append({
            "symbol": name,
            "weak": weak,
            "ref_kind": "weak" if weak else "strong",
            "ordinal": lib_ord,
            "library": lib_name_fn(lib_ord),
            "source": "chained_fixups",
            "addend": addend,
        })
        meta["imports_parsed"] += 1
    return imports, meta


# ---------------------------------------------------------------------------
# Slice parser
# ---------------------------------------------------------------------------
def _empty_slice(path: str, rel_path: str, arch: str = "?", error: str | None = None) -> dict:
    return {
        "path": path,
        "relative_path": rel_path,
        "arch": arch,
        "cputype": 0,
        "cpusubtype": 0,
        "filetype": 0,
        "filetype_name": "",
        "magic": "",
        "endianness": "",
        "bits": 64,
        "flags": 0,
        "two_level": False,
        "weak_defines": False,
        "binds_to_weak": False,
        "install_name": "",
        "platform": None,
        "min_os": None,
        "sdk": None,
        "load_commands": [],
        "entryoff": None,
        "weak_bind_size": 0,
        "dylibs": [],
        "rpaths": [],
        "imports": [],
        "exports": [],
        "has_export_trie": False,
        "export_flags": [],
        "export_trie_source": None,
        "chained_fixups": {"present": False},
        "objc": {},
        "segments": [],
        "sections": [],
        "error": error,
        "errors": [error] if error else [],
        "unsupported": [],
        "parse_status": "error" if error else "ok",
    }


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

    info = _empty_slice(path, rel_path, arch_name(cputype, cpusubtype))
    info.update({
        "cputype": cputype,
        "cpusubtype": cpusubtype,
        "filetype": filetype,
        "filetype_name": FILETYPE_NAMES.get(filetype, f"MH_{filetype}"),
        "magic": f"{magic:#x}",
        "endianness": "little" if endian == "<" else "big",
        "bits": 64 if is64 else 32,
        "flags": flags,
        "two_level": bool(flags & MH_TWOLEVEL),
        "weak_defines": bool(flags & MH_WEAK_DEFINES),
        "binds_to_weak": bool(flags & MH_BINDS_TO_WEAK),
    })

    off = hdr_size
    end_cmds = min(len(data), hdr_size + sizeofcmds)
    symtab = None
    export_off = export_size = None
    export_source = None
    chained_off = chained_size = None
    dylib_cmds = []  # (ordinal, install_name, load_type)
    segments = []
    sections = []
    errors = []
    unsupported = []

    for _ in range(ncmds):
        if off + 8 > end_cmds:
            errors.append("truncated load commands")
            break
        cmd, cmdsize = struct.unpack(endian + "II", data[off:off + 8])
        if cmdsize < 8 or off + cmdsize > end_cmds:
            errors.append(f"bad load command size {cmdsize} for cmd {cmd:#x}")
            break
        info["load_commands"].append(cmd)
        if cmd == LC_MAIN:
            if cmdsize >= 24:
                info["entryoff"] = struct.unpack_from(endian + "Q", data, off + 8)[0]
            else:
                errors.append("truncated LC_MAIN")
        elif cmd in DYLIB_LOAD_CMDS:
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
                info["weak_bind_size"] = vals[5]
                export_off, export_size = vals[8], vals[9]
                export_source = "LC_DYLD_INFO_ONLY" if cmd == LC_DYLD_INFO_ONLY else "LC_DYLD_INFO"
        elif cmd == LC_DYLD_EXPORTS_TRIE:
            if cmdsize >= 16:
                export_off, export_size = struct.unpack(endian + "II", data[off + 8:off + 16])
                export_source = "LC_DYLD_EXPORTS_TRIE"
        elif cmd == LC_DYLD_CHAINED_FIXUPS:
            if cmdsize >= 16:
                chained_off, chained_size = struct.unpack(endian + "II", data[off + 8:off + 16])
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
        elif cmd in (LC_SEGMENT_64, LC_SEGMENT):
            try:
                if cmd == LC_SEGMENT_64 and cmdsize >= 72:
                    segname = data[off + 8:off + 24].split(b"\0", 1)[0].decode("utf-8", "replace")
                    vmaddr, vmsize, fileoff, filesize, maxprot, initprot, nsects, sflags = \
                        struct.unpack(endian + "QQQQiiII", data[off + 24:off + 72])
                    seg = {"segname": segname, "vmaddr": vmaddr, "vmsize": vmsize,
                           "fileoff": fileoff, "filesize": filesize,
                           "maxprot": maxprot, "initprot": initprot, "flags": sflags}
                    segments.append(seg)
                    soff = off + 72
                    for _i in range(nsects):
                        if soff + 80 > off + cmdsize:
                            break
                        sectname = data[soff:soff + 16].split(b"\0", 1)[0].decode("utf-8", "replace")
                        ssegname = data[soff + 16:soff + 32].split(b"\0", 1)[0].decode("utf-8", "replace")
                        addr, size, offset, align, reloff, nreloc, sflags, r1, r2, r3 = \
                            struct.unpack(endian + "QQIIIIIIII", data[soff + 32:soff + 80])
                        sections.append({"sectname": sectname, "segname": ssegname,
                                         "addr": addr, "size": size, "offset": offset,
                                         "align": align, "flags": sflags})
                        soff += 80
                elif cmd == LC_SEGMENT and cmdsize >= 56:
                    segname = data[off + 8:off + 24].split(b"\0", 1)[0].decode("utf-8", "replace")
                    vmaddr, vmsize, fileoff, filesize, maxprot, initprot, nsects, sflags = \
                        struct.unpack(endian + "IIIIiiII", data[off + 24:off + 56])
                    segments.append({"segname": segname, "vmaddr": vmaddr, "vmsize": vmsize,
                                     "fileoff": fileoff, "filesize": filesize,
                                     "maxprot": maxprot, "initprot": initprot, "flags": sflags})
                    soff = off + 56
                    for _i in range(nsects):
                        if soff + 68 > off + cmdsize:
                            break
                        sectname = data[soff:soff + 16].split(b"\0", 1)[0].decode("utf-8", "replace")
                        ssegname = data[soff + 16:soff + 32].split(b"\0", 1)[0].decode("utf-8", "replace")
                        addr, size, offset, align, reloff, nreloc, sflags, r1, r2 = \
                            struct.unpack(endian + "IIIIIIIII", data[soff + 32:soff + 68])
                        sections.append({"sectname": sectname, "segname": ssegname,
                                         "addr": addr, "size": size, "offset": offset,
                                         "align": align, "flags": sflags})
                        soff += 68
            except struct.error as e:
                errors.append(f"segment command: {e}")
        off += cmdsize

    info["segments"] = segments
    info["sections"] = sections
    info["errors"] = errors
    info["unsupported"] = unsupported

    def lib_name_for_ordinal(ordinal: int) -> str:
        if ordinal == 0:
            if filetype == 1:
                return "@unbound"
            if info["two_level"]:
                return "@self"
            return "@flat_namespace"
        if ordinal == 0xFE:
            return "@dynamic_lookup"
        if ordinal == 0xFF:
            return "@executable"
        if 1 <= ordinal <= len(dylib_cmds):
            return dylib_cmds[ordinal - 1][1]
        return f"@ordinal_{ordinal}"

    # Symbol table: imports (undefined external) and fallback exports.
    symtab_imports = []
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
                    symtab_imports.append({
                        "symbol": name,
                        "weak": weak,
                        "ref_kind": "weak" if weak else "strong",
                        "ordinal": ordinal,
                        "library": lib_name_for_ordinal(ordinal),
                        "source": "symtab",
                    })
                elif is_ext and sym_type in (N_SECT, N_ABS, N_INDR):
                    symtab_exports.append({
                        "symbol": name,
                        "kind": "weak_definition" if (n_desc & N_WEAK_DEF) else "regular",
                        "weak_def": bool(n_desc & N_WEAK_DEF),
                    })
        else:
            errors.append("symbol table out of bounds")

    # Chained fixups imports.
    chained_imports = []
    chained_meta = {"present": False}
    if chained_off is not None and chained_size:
        try:
            chained_imports, chained_meta = parse_chained_fixups_imports(
                data, chained_off, chained_size, endian, lib_name_for_ordinal)
            errors.extend(chained_meta.get("errors", []))
            unsupported.extend(chained_meta.get("unsupported", []))
        except Exception as e:  # noqa: BLE001
            chained_meta = {"present": True, "errors": [f"chained fixups: {e}"], "unsupported": []}
            errors.append(f"chained fixups: {e}")
    info["chained_fixups"] = chained_meta

    # Merge imports: chained-fixups entries are authoritative for library ordinal
    # and weak flag when the same symbol is also present in LC_SYMTAB.
    merged: "OrderedDict[tuple[str, str], dict]" = OrderedDict()
    for imp in symtab_imports:
        merged[(imp["symbol"], imp["library"])] = imp
    for imp in chained_imports:
        key = (imp["symbol"], imp["library"])
        if key in merged:
            prev = merged[key]
            prev["weak"] = imp["weak"]
            prev["ref_kind"] = imp["ref_kind"]
            prev["source"] = "symtab+chained_fixups"
        else:
            # If symtab had the same symbol with an unbound ordinal, replace it.
            replaced = None
            for k in list(merged.keys()):
                if k[0] == imp["symbol"] and merged[k]["ordinal"] == 0:
                    replaced = k
                    break
            if replaced is not None:
                del merged[replaced]
            merged[key] = imp
    imports = list(merged.values())
    for imp in imports:
        kind, name = classify_objc_symbol(imp["symbol"])
        if kind:
            imp["objc_kind"] = kind
            imp["objc_name"] = name
        imp["namespace"] = "object" if filetype == 1 else (
            "two_level" if info["two_level"] else "flat")
        imp["ordinal_valid"] = (imp["ordinal"] in (0, 0xFE, 0xFF) or
                                1 <= imp["ordinal"] <= len(dylib_cmds))
        if not imp["ordinal_valid"]:
            errors.append(f"import {imp['symbol']}: invalid library ordinal {imp['ordinal']}")
    info["imports"] = imports

    # Export trie is authoritative for dynamic exports.
    trie_exports = []
    if export_off is not None and export_size and export_off + export_size <= len(data):
        info["has_export_trie"] = True
        try:
            trie_exports = parse_export_trie(data[export_off:export_off + export_size])
        except Exception as e:  # malformed trie: fall back below
            errors.append(f"export trie: {e}")
            info["has_export_trie"] = False
    elif export_off is not None and export_size:
        errors.append("export trie out of bounds")
        info["has_export_trie"] = False
    info["export_trie_source"] = export_source if info["has_export_trie"] else "LC_SYMTAB"

    exports = []
    if trie_exports:
        info["export_flags"] = sorted({e["flags"] for e in trie_exports if e["flags"]})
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
        seen = {}
        for e in symtab_exports:
            prev = seen.get(e["symbol"])
            if prev is None or e["weak_def"]:
                seen[e["symbol"]] = e
        exports = list(seen.values())
    dedup = OrderedDict()
    for e in exports:
        dedup.setdefault(e["symbol"], e)
    exports = list(dedup.values())
    for e in exports:
        kind, name = classify_objc_symbol(e["symbol"])
        if kind:
            e["objc_kind"] = kind
            e["objc_name"] = name
    info["exports"] = exports

    # Objective-C class list (best effort; failure is reported, never treated as zero).
    objc = {
        "classes_defined": sorted({e["objc_name"] for e in exports
                                   if e.get("objc_kind") == "class" and e.get("objc_name")}),
        "metaclasses_defined": sorted({e["objc_name"] for e in exports
                                       if e.get("objc_kind") == "metaclass" and e.get("objc_name")}),
        "classes_imported": sorted({i["objc_name"] for i in imports
                                    if i.get("objc_kind") == "class" and i.get("objc_name")}),
        "metaclasses_imported": sorted({i["objc_name"] for i in imports
                                        if i.get("objc_kind") == "metaclass" and i.get("objc_name")}),
    }
    if sections:
        cl = parse_objc_classlist(data, sections, segments, is64, endian,
                                  bool(chained_meta.get("present")))
        objc.update(cl)
        # Class list parsing is best-effort metadata: its failures are kept in
        # objc.errors and unsupported is surfaced separately, not as a fatal
        # slice parse error (the dependency/symbol tables are still valid).
        unsupported.extend(cl.get("unsupported", []))
    info["objc"] = objc

    info["errors"] = errors
    info["unsupported"] = unsupported
    if errors:
        info["error"] = errors[0]
        info["parse_status"] = "partial"
    else:
        info["parse_status"] = "ok"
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
                s = _empty_slice(path, rel_path, aname, "slice out of bounds")
                s.update({"cputype": cputype, "cpusubtype": cpusub})
                slices.append(s)
                continue
            try:
                s = parse_slice(data[offset:offset + size], path, rel_path)
                s["fat_offset"] = offset
                s["fat_size"] = size
                slices.append(s)
            except MachOError as e:
                s = _empty_slice(path, rel_path, aname, str(e))
                s.update({"cputype": cputype, "cpusubtype": cpusub})
                slices.append(s)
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
        self._file_cache: dict[tuple[str, str], tuple[dict | None, str, str]] = {}
        self._exports_cache: dict[tuple[str, str], tuple[str, dict | None, str]] = {}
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

    def _load(self, path: str, arch: str) -> tuple[dict | None, str, str]:
        key = (path, arch)
        if key in self._file_cache:
            return self._file_cache[key]
        result: tuple[dict | None, str, str] = (None, "parse_error", "not parsed")
        try:
            slices, err = parse_macho_file(path, "", {arch})
            if err:
                result = (None, "parse_error", err)
            elif not slices:
                result = (None, "arch_missing", f"no {arch} slice")
            else:
                sl = slices[0]
                if sl.get("parse_status") == "error":
                    result = (None, "parse_error", sl.get("error") or "slice parse error")
                else:
                    result = (sl, "ok", "")
        except Exception as e:  # noqa: BLE001
            result = (None, "parse_error", str(e))
        self._file_cache[key] = result
        return result

    def slice_status(self, install_name: str, arch: str) -> tuple[str, dict | None, str]:
        path = self.resolve_path(install_name)
        if not path:
            return "missing_file", None, "file not installed"
        sl, status, detail = self._load(path, arch)
        return status, sl, detail

    def exports_status(self, install_name: str, arch: str, _stack=None):
        """Return (status, exports_dict_or_None, detail).

        status: ok | missing_file | arch_missing | parse_error
        """
        key = (install_name, arch)
        if _stack is None and key in self._exports_cache:
            return self._exports_cache[key]
        if _stack is None:
            _stack = []
        if install_name in _stack:
            return "ok", {}, "cycle"
        path = self.resolve_path(install_name)
        if not path:
            res = ("missing_file", None, "file not installed")
            if _stack == []:
                self._exports_cache[key] = res
            return res
        sl, status, detail = self._load(path, arch)
        if status != "ok":
            res = (status, None, detail)
            if _stack == []:
                self._exports_cache[key] = res
            return res
        out: dict[str, dict] = {}
        for e in sl.get("exports", []):
            sym = e["symbol"]
            entry = {"origin": path, "kind": e.get("kind", "regular"),
                     "via": list(_stack) + [install_name]}
            if e.get("kind") == "reexport":
                target_lib = e.get("reexport_library")
                entry["reexport_library"] = target_lib
                if target_lib and not target_lib.startswith("@"):
                    tstatus, target_ex, _td = self.exports_status(target_lib, arch, _stack + [install_name])
                    imported_name = e.get("reexport_name", sym)
                    if tstatus == "ok" and target_ex and imported_name in target_ex:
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
        for d in sl.get("dylibs", []):
            if d["load_type"] != "reexport":
                continue
            target = d["install_name"]
            if target.startswith("@"):
                continue
            tstatus, sub, _td = self.exports_status(target, arch, _stack + [install_name])
            if tstatus != "ok" or not sub:
                continue
            for sym, e in sub.items():
                if sym not in out:
                    via = e.get("via", [target])
                    if not via or via[0] != install_name:
                        via = [install_name] + via
                    out[sym] = {"origin": e.get("origin", path),
                                "kind": e.get("kind", "regular"),
                                "via": via}
        res = ("ok", out, "")
        if _stack == []:
            self._exports_cache[key] = res
        return res

    def exports(self, install_name: str, arch: str, _stack=None) -> dict | None:
        """Backward-compatible helper: returns exports dict or None."""
        status, ex, _detail = self.exports_status(install_name, arch, _stack)
        if status != "ok":
            return None
        return ex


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
# Analysis helpers
# ---------------------------------------------------------------------------
SYSTEM_PREFIXES = ("/System/", "/usr/lib/", "/usr/local/lib/")


def is_system_library(name: str) -> bool:
    return name.startswith(SYSTEM_PREFIXES)


SPECIAL_TOKENS = {"@dynamic_lookup", "@self", "@flat_namespace", "@executable", "@unbound"}


def is_special_token(name: str) -> bool:
    return name in SPECIAL_TOKENS or name.startswith("@ordinal_")


def framework_name_from_path(path: str) -> str | None:
    m = re.search(r"/([^/]+)\.framework/", "/" + path.lstrip("/"))
    return m.group(1) if m else None


def _norm_abs(p: str) -> str:
    return os.path.normpath(os.path.abspath(p))


def _real_abs(p: str) -> str:
    return os.path.realpath(os.path.abspath(p))


def _is_macho_file(path: str) -> bool:
    try:
        with open(path, "rb") as f:
            head = f.read(8)
        return _is_macho_magic(head)
    except OSError:
        return False


def collect_macho_files(target: str, arch_filter: set[str] | None, *, links=None):
    files = []
    errors = []
    stats = {"macho_files_seen": 0, "parse_failures": 0}
    if os.path.isfile(target):
        candidates = [(target, os.path.basename(target))]
    else:
        candidates = []

        def walk_error(exc):
            errors.append({"path": os.path.relpath(exc.filename, target), "error": str(exc)})
            stats["parse_failures"] += 1

        for root, dirs, names in os.walk(target, onerror=walk_error):
            dirs.sort()
            if links is not None:
                # Record link text for in-memory lookup only. Never open its target.
                for n in dirs + names:
                    p = os.path.join(root, n)
                    if os.path.islink(p):
                        links[os.path.relpath(p, target)] = os.readlink(p)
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
            stats["parse_failures"] += 1
            continue
        if not _is_macho_magic(head):
            continue
        stats["macho_files_seen"] += 1
        slices, err = parse_macho_file(p, rel, arch_filter)
        if err:
            errors.append({"path": rel, "error": err})
            stats["parse_failures"] += 1
            continue
        for s in slices:
            if s.get("errors"):
                for e in s["errors"]:
                    errors.append({"path": rel, "arch": s.get("arch"), "error": e})
                if s.get("parse_status") == "error":
                    stats["parse_failures"] += 1
            files.append(s)
    return files, errors, stats


def discover_bundles(target: str):
    """Find .app bundles (including target itself) and parse Contents/Info.plist."""
    bundles = []
    if not os.path.isdir(target):
        return bundles
    roots = []
    if target.endswith(".app") and os.path.isdir(os.path.join(target, "Contents")):
        roots.append(target)
    for root, dirs, names in os.walk(target):
        dirs.sort()
        if root == target:
            continue
        if root.endswith(".app") and os.path.isdir(os.path.join(root, "Contents")):
            roots.append(root)
        # avoid walking into deep irrelevant trees but keep nested .app discovery
        if len(roots) > 400:
            break
    seen = set()
    for b in roots:
        b = os.path.normpath(b)
        if b in seen:
            continue
        seen.add(b)
        info = {
            "path": os.path.relpath(b, target) if b != target else ".",
            "abs_path": _norm_abs(b),
            "identifier": None,
            "name": None,
            "executable": None,
            "executable_path": None,
            "version": None,
            "short_version": None,
            "minimum_os": None,
            "supported_platforms": [],
            "error": None,
        }
        plist = os.path.join(b, "Contents", "Info.plist")
        try:
            with open(plist, "rb") as f:
                data = plistlib.load(f)
            info["identifier"] = data.get("CFBundleIdentifier")
            info["name"] = data.get("CFBundleName") or data.get("CFBundleDisplayName")
            info["executable"] = data.get("CFBundleExecutable")
            info["version"] = data.get("CFBundleVersion")
            info["short_version"] = data.get("CFBundleShortVersionString")
            info["minimum_os"] = data.get("LSMinimumSystemVersion")
            info["supported_platforms"] = data.get("CFBundleSupportedPlatforms", []) or []
            if info["executable"]:
                ep = os.path.join(b, "Contents", "MacOS", info["executable"])
                if os.path.isfile(ep):
                    info["executable_path"] = _norm_abs(ep)
        except Exception as e:  # noqa: BLE001
            info["error"] = str(e)
        bundles.append(info)
    return bundles


def _expand_rpath(rp: str, image_path: str, main_exe_dir: str | None) -> str:
    image_dir = os.path.dirname(_norm_abs(image_path))
    if rp.startswith("@loader_path"):
        return os.path.normpath(os.path.join(image_dir, rp[len("@loader_path"):].lstrip("/")))
    if rp.startswith("@executable_path") and main_exe_dir:
        return os.path.normpath(os.path.join(main_exe_dir, rp[len("@executable_path"):].lstrip("/")))
    if rp.startswith("/"):
        return os.path.normpath(rp)
    return os.path.normpath(os.path.join(image_dir, rp))


def _expand_rpaths(slice_obj: dict, main_exe_dir: str | None) -> list[str]:
    out = []
    for rp in slice_obj.get("rpaths", []):
        out.append(_expand_rpath(rp, slice_obj["path"], main_exe_dir))
    return out


def analyze(target: str, arch_filter: set[str] | None, darling_root: str | None) -> dict:
    root = darling_root or default_darling_root()
    index = DarlingIndex(root) if root else None
    slices, errors, collect_stats = collect_macho_files(target, arch_filter)
    bundles = discover_bundles(target)

    # Choose top-level main bundle and main executable.
    main_bundle = None
    if bundles:
        for b in bundles:
            if b["path"] == ".":
                main_bundle = b
                break
        if main_bundle is None:
            main_bundle = min(bundles, key=lambda b: (b["path"].count("/"), b["path"]))
    main_exe_abs = None
    if main_bundle and main_bundle.get("executable_path"):
        main_exe_abs = _real_abs(main_bundle["executable_path"])
    if main_exe_abs is None:
        for s in slices:
            if s.get("filetype") == 2:
                main_exe_abs = _real_abs(s["path"])
                break
    main_exe_dir = os.path.dirname(main_exe_abs) if main_exe_abs else None
    main_exe_rel = None
    if main_exe_abs:
        try:
            main_exe_rel = os.path.relpath(main_exe_abs, os.path.abspath(target))
        except ValueError:
            main_exe_rel = main_exe_abs

    # Index scanned slices by absolute path and arch.
    abs_slices: dict[str, list[dict]] = defaultdict(list)
    for s in slices:
        abs_slices[_norm_abs(s["path"])].append(s)
        rp = _real_abs(s["path"])
        if rp != _norm_abs(s["path"]):
            abs_slices[rp].append(s)
    slice_by_key: dict[tuple[str, str], dict] = {}
    for s in slices:
        arch_k = s.get("arch", "?")
        slice_by_key[(_norm_abs(s["path"]), arch_k)] = s
        slice_by_key[(_real_abs(s["path"]), arch_k)] = s
    # LC_ID_DYLIB map: install_name -> list of abs paths
    bundle_ids: dict[str, list[str]] = defaultdict(list)
    for s in slices:
        if s.get("install_name"):
            for p_abs in {_norm_abs(s["path"]), _real_abs(s["path"])}:
                bundle_ids[s["install_name"]].append(p_abs)
                bundle_ids[os.path.basename(s["install_name"])].append(p_abs)

    target_abs = _norm_abs(target) if os.path.isdir(target) else os.path.dirname(_norm_abs(target))
    target_abs_dir = _real_abs(target) if os.path.isdir(target) else _real_abs(os.path.dirname(_norm_abs(target)))

    def is_inside_target(path: str) -> bool:
        try:
            p = _real_abs(path)
            return p == target_abs_dir or p.startswith(target_abs_dir + os.sep)
        except Exception:
            return False

    # Resolve dependencies per slice, with rpath inheritance along the load chain.
    resolution_cache: dict[tuple[str, str], dict] = {}

    def resolve_dependency(name: str, from_slice: dict, rpath_chain: list[str]) -> dict:
        res = {
            "name": name,
            "status": "unresolved",
            "resolved_path": None,
            "resolved_relative_path": None,
            "resolved_via": None,
            "rpath_used": None,
            "candidates_tried": [],
        }
        if is_system_library(name):
            res["status"] = "system"
            return res
        if name.startswith("@") and name in ("@self", "@dynamic_lookup", "@executable",
                                              "@flat_namespace", "@unbound") or name.startswith("@ordinal_"):
            res["status"] = "special"
            return res
        from_path = _real_abs(from_slice["path"])
        candidates = []
        if name.startswith("@loader_path/"):
            candidates.append(("loader_path", os.path.normpath(
                os.path.join(os.path.dirname(from_path), name[len("@loader_path/"):]))))
        elif name.startswith("@executable_path/"):
            if main_exe_dir:
                candidates.append(("executable_path", os.path.normpath(
                    os.path.join(main_exe_dir, name[len("@executable_path/"):]))))
        elif name.startswith("@rpath/"):
            suffix = name[len("@rpath/"):]
            for rp in rpath_chain:
                candidates.append((f"rpath:{rp}", os.path.normpath(os.path.join(rp, suffix))))
        elif name.startswith("/"):
            candidates.append(("absolute", os.path.normpath(name)))
        else:
            candidates.append(("relative_loader", os.path.normpath(
                os.path.join(os.path.dirname(from_path), name))))
            candidates.append(("relative_target", os.path.normpath(
                os.path.join(target_abs_dir, name))))
        # Fallback: LC_ID_DYLIB match for @rpath / @loader_path / bare names.
        id_paths = bundle_ids.get(name) or bundle_ids.get(os.path.basename(name))
        if id_paths:
            for p in id_paths:
                candidates.append(("lc_id_match", p))
        for via, cand in candidates:
            res["candidates_tried"].append(cand)
            if os.path.isfile(cand) and _is_macho_file(cand):
                real_cand = _real_abs(cand)
                res["status"] = "bundle_resolved" if is_inside_target(real_cand) else "external_resolved"
                res["resolved_path"] = real_cand
                res["resolved_relative_path"] = os.path.relpath(real_cand, target_abs_dir) \
                    if is_inside_target(real_cand) else real_cand
                res["resolved_via"] = via
                if via.startswith("rpath:"):
                    res["rpath_used"] = via.split(":", 1)[1]
                return res
        # Unresolved @rpath is explicitly recorded; never silently dropped.
        res["status"] = "bundle_unresolved" if name.startswith("@") else "external_unresolved"
        return res

    # BFS from every bundle executable, carrying inherited rpaths.
    reachable_roles: dict[tuple[str, str], str] = {}
    for b in bundles:
        exe = b.get("executable_path")
        if not exe:
            continue
        exe = _real_abs(exe)
        exe_slices = abs_slices.get(exe, [])
        for exe_s in exe_slices:
            arch = exe_s.get("arch", "?")
            key = (exe, arch)
            if key in resolution_cache:
                continue
            exe_rpaths = _expand_rpaths(exe_s, main_exe_dir)
            is_top = (exe == main_exe_abs)
            reachable_roles.setdefault(key, "main_executable" if is_top else "nested_app_executable")
            queue = deque([(exe_s, exe_rpaths)])
            visited = {key}
            while queue:
                cur_s, cur_rpaths = queue.popleft()
                cur_abs = _real_abs(cur_s["path"])
                ckey = (cur_abs, cur_s.get("arch", "?"))
                if ckey in resolution_cache:
                    dep_res_list = resolution_cache[ckey]["dylibs"]
                else:
                    dep_res_list = []
                    for d in cur_s.get("dylibs", []):
                        r = resolve_dependency(d["install_name"], cur_s, cur_rpaths)
                        d.update({
                            "resolved_status": r["status"],
                            "resolved_path": r["resolved_path"],
                            "resolved_relative_path": r["resolved_relative_path"],
                            "resolved_via": r["resolved_via"],
                            "rpath_used": r["rpath_used"],
                            "candidates_tried": r["candidates_tried"],
                        })
                        dep_res_list.append(d)
                        if r["status"] in ("bundle_resolved", "external_resolved"):
                            child_path = r["resolved_path"]
                            child_s = slice_by_key.get((child_path, cur_s.get("arch", "?")))
                            if child_s is None:
                                # arch slice absent: record and continue
                                continue
                            child_key = (child_path, cur_s.get("arch", "?"))
                            if child_key in visited:
                                continue
                            visited.add(child_key)
                            reachable_roles.setdefault(
                                child_key,
                                "reachable_from_main" if is_top else "nested_app_dependency")
                            child_own = _expand_rpaths(child_s, main_exe_dir)
                            child_chain = child_own + [x for x in cur_rpaths if x not in child_own]
                            queue.append((child_s, child_chain))
                    resolution_cache[ckey] = {"dylibs": dep_res_list, "rpaths": cur_rpaths}

    # Resolve any slices not reached by a bundle executable (helpers, plugins, standalone).
    for s in slices:
        abs_p = _real_abs(s["path"])
        arch = s.get("arch", "?")
        key = (abs_p, arch)
        if key in resolution_cache:
            continue
        own = _expand_rpaths(s, main_exe_dir)
        if main_exe_dir:
            for rp in _expand_rpaths({"rpaths": [], "path": main_exe_abs or abs_p}, main_exe_dir):
                if rp not in own:
                    own.append(rp)
        deps = []
        for d in s.get("dylibs", []):
            r = resolve_dependency(d["install_name"], s, own)
            d.update({
                "resolved_status": r["status"],
                "resolved_path": r["resolved_path"],
                "resolved_relative_path": r["resolved_relative_path"],
                "resolved_via": r["resolved_via"],
                "rpath_used": r["rpath_used"],
                "candidates_tried": r["candidates_tried"],
            })
            deps.append(d)
        resolution_cache[key] = {"dylibs": deps, "rpaths": own}

    # Assign roles for all slices.
    for s in slices:
        abs_p = _real_abs(s["path"])
        arch = s.get("arch", "?")
        key = (abs_p, arch)
        role = reachable_roles.get(key)
        if role is None:
            if s.get("filetype") == 8:
                role = "plugin_or_bundle_unreachable"
            elif s.get("filetype") == 6:
                role = "bundled_dylib_unreachable"
            elif s.get("filetype") == 2:
                role = "other_executable_unreachable"
            else:
                role = "not_reachable_from_main"
        s["role"] = role
        s["reachable_from_main"] = role in ("main_executable", "reachable_from_main")
        s["rpaths_expanded"] = _expand_rpaths(s, main_exe_dir)
        s["effective_rpaths"] = resolution_cache.get(key, {}).get("rpaths", [])
        # Per-file unresolved dependency list (explicit, not silently ignored).
        unresolved = [d["install_name"] for d in s.get("dylibs", [])
                      if d.get("resolved_status") in ("bundle_unresolved", "external_unresolved")]
        s["unresolved_dependencies"] = unresolved
        if s.get("chained_fixups"):
            cf = s["chained_fixups"]
            s["has_chained_fixups"] = bool(cf.get("present"))
        else:
            s["has_chained_fixups"] = False

    # Aggregate library usage.
    lib_users: dict[str, set[str]] = defaultdict(set)
    lib_imports: dict[str, dict[str, dict]] = defaultdict(dict)
    lib_meta: dict[str, dict] = {}
    unresolved_deps: dict[str, dict] = {}

    def dylib_for_ordinal(s: dict, ordinal: int):
        for d in s.get("dylibs", []):
            if d.get("ordinal") == ordinal:
                return d
        return None

    # Determine per-import status.
    for s in slices:
        rel = s.get("relative_path") or s.get("path")
        arch = s.get("arch", "?")
        for d in s.get("dylibs", []):
            lib = d["install_name"]
            lib_meta.setdefault(lib, {"load_types": set()})["load_types"].add(d["load_type"])
            lib_users[lib].add(rel)
            if d.get("resolved_status") in ("bundle_unresolved", "external_unresolved"):
                u = unresolved_deps.setdefault(lib, {"install_name": lib, "users": set(),
                                                     "archs": set(), "resolved_status": d.get("resolved_status"),
                                                     "candidates_tried": d.get("candidates_tried", [])})
                u["users"].add(rel)
                u["archs"].add(arch)
        for imp in s.get("imports", []):
            lib = imp["library"]
            sym = imp["symbol"]
            weak = imp["weak"]
            lib_meta.setdefault(lib, {"load_types": set()})
            lib_users[lib].add(rel)
            entry = lib_imports[lib].get(sym)
            if entry is None:
                entry = {"weak_all": True, "strong_any": False, "users": set(), "archs": set(),
                         "statuses": set(), "reasons": set()}
                lib_imports[lib][sym] = entry
            entry["weak_all"] = entry["weak_all"] and weak
            entry["strong_any"] = entry["strong_any"] or (not weak)
            entry["users"].add(rel)
            entry["archs"].add(arch)

            if is_system_library(lib):
                if index:
                    status, ex, detail = index.exports_status(lib, arch)
                else:
                    status, ex, detail = "missing_file", None, "no darling root"
                if status == "ok" and ex is not None:
                    if sym in ex:
                        imp["status"] = "ok"
                        imp["darling_origin"] = ex[sym].get("origin", "")
                        if ex[sym].get("via"):
                            imp["darling_via"] = ex[sym]["via"]
                    else:
                        imp["status"] = "symbol_missing"
                elif status == "missing_file":
                    imp["status"] = "library_missing"
                elif status == "arch_missing":
                    imp["status"] = "library_arch_missing"
                else:
                    imp["status"] = "library_parse_error"
                    imp["darling_detail"] = detail
            elif lib.startswith("@"):
                if lib in ("@dynamic_lookup", "@self", "@flat_namespace", "@executable", "@unbound") \
                        or lib.startswith("@ordinal_"):
                    imp["status"] = "special"
                else:
                    dep = dylib_for_ordinal(s, imp["ordinal"])
                    if dep and dep.get("resolved_status") in ("bundle_resolved", "external_resolved"):
                        child_path = dep.get("resolved_path")
                        child_s = slice_by_key.get((child_path, arch))
                        if child_s is None:
                            imp["status"] = "bundle_arch_missing"
                        else:
                            bex = {e["symbol"]: e for e in child_s.get("exports", [])}
                            if sym in bex:
                                imp["status"] = "ok"
                                imp["bundle_origin"] = child_s.get("relative_path", child_path)
                            else:
                                imp["status"] = "symbol_missing"
                    else:
                        imp["status"] = "bundle_unresolved"
            else:
                dep = dylib_for_ordinal(s, imp["ordinal"])
                if dep and dep.get("resolved_status") in ("bundle_resolved", "external_resolved"):
                    child_path = dep.get("resolved_path")
                    child_s = slice_by_key.get((child_path, arch))
                    if child_s is None:
                        imp["status"] = "bundle_arch_missing"
                    else:
                        bex = {e["symbol"]: e for e in child_s.get("exports", [])}
                        if sym in bex:
                            imp["status"] = "ok"
                            imp["bundle_origin"] = child_s.get("relative_path", child_path)
                        else:
                            imp["status"] = "symbol_missing"
                else:
                    imp["status"] = "bundle_unresolved"
            imp["user_role"] = s.get("role")
            file_status = imp["status"]
            entry["statuses"].add(file_status)
            if file_status != "ok":
                entry["reasons"].add(file_status)

    # Aggregate library summaries.
    libraries = []
    all_libs = set(lib_users) | set(lib_imports)
    for lib in sorted(all_libs):
        # Determine category from usage/resolution.
        resolved_paths = []
        for s in slices:
            for d in s.get("dylibs", []):
                if d["install_name"] == lib and d.get("resolved_path"):
                    resolved_paths.append(d["resolved_path"])
        if is_system_library(lib):
            category = "system"
        elif is_special_token(lib):
            category = "special"
        elif resolved_paths and all(is_inside_target(p) for p in resolved_paths):
            category = "bundle"
        elif resolved_paths:
            category = "external"
        else:
            category = "bundle_or_other"
        meta = lib_meta.get(lib, {"load_types": set()})
        summary = {
            "install_name": lib,
            "category": category,
            "framework": framework_name_from_path(lib) or framework_name_from_path(resolved_paths[0] if resolved_paths else ""),
            "load_types": sorted(meta.get("load_types", [])),
            "users": sorted(lib_users.get(lib, set())),
            "users_startup": [],
            "users_optional": [],
            "imports_total": 0,
            "satisfied": 0,
            "missing_strong": [],
            "missing_weak": [],
            "status": "unknown",
            "present": None,
            "darling_path": None,
            "darling_status": None,
            "darling_arch_available": None,
            "export_origins": [],
            "resolved_paths": sorted(set(resolved_paths)),
        }
        # startup/optional split
        startup_users = set()
        for s in slices:
            rel = s.get("relative_path") or s.get("path")
            if rel in lib_users.get(lib, set()) and s.get("role") in (
                    "main_executable", "reachable_from_main"):
                startup_users.add(rel)
        summary["users_startup"] = sorted(startup_users)
        summary["users_optional"] = sorted(set(lib_users.get(lib, set())) - startup_users)

        if category == "system":
            if index:
                if lib not in getattr(index, "_resolved_cache", {}):
                    index.resolve_path(lib)
                summary["darling_path"] = index.resolve_path(lib)
                if summary["darling_path"] is None:
                    summary["present"] = False
                    summary["status"] = "missing"
                    summary["darling_status"] = "missing_file"
                else:
                    summary["present"] = True
                    # status filled after per-symbol evaluation
            else:
                summary["present"] = False
                summary["status"] = "missing"
                summary["darling_status"] = "missing_file"
        elif category == "special":
            summary["status"] = "special"
        elif category in ("bundle", "bundle_or_other"):
            if resolved_paths:
                summary["present"] = True
                summary["bundle_path"] = resolved_paths[0]
                summary["status"] = "ok"
            else:
                summary["present"] = False
                summary["status"] = "bundle_unresolved"
        else:
            if resolved_paths:
                summary["present"] = True
                summary["status"] = "ok"
            else:
                summary["present"] = False
                summary["status"] = "unresolved"

        syms = lib_imports.get(lib, {})
        summary["imports_total"] = len(syms)
        origins = set()
        for sym, info in sorted(syms.items()):
            archs = sorted(info["archs"])
            missing_items = []
            for arch in archs:
                if category == "system":
                    status, ex, detail = (index.exports_status(lib, arch) if index
                                          else ("missing_file", None, "no darling root"))
                    if status == "ok" and ex is not None:
                        if sym not in ex:
                            missing_items.append((arch, "symbol_missing"))
                        elif ex[sym].get("origin"):
                            origins.add(ex[sym]["origin"])
                    elif status == "missing_file":
                        missing_items.append((arch, "library_missing"))
                    elif status == "arch_missing":
                        missing_items.append((arch, "arch_missing"))
                    else:
                        missing_items.append((arch, "parse_error"))
                elif category in ("bundle", "bundle_or_other", "external"):
                    child = None
                    for s in slices:
                        for d in s.get("dylibs", []):
                            if d["install_name"] == lib and d.get("resolved_path"):
                                child = slice_by_key.get((d["resolved_path"], arch))
                                if child:
                                    break
                        if child:
                            break
                    if child is None:
                        missing_items.append((arch, "bundle_unresolved"))
                    else:
                        bex = {e["symbol"] for e in child.get("exports", [])}
                        if sym not in bex:
                            missing_items.append((arch, "symbol_missing"))
                elif category == "special":
                    missing_items.append((arch, "special"))
            if missing_items:
                reasons = sorted({r for _a, r in missing_items})
                item = {
                    "symbol": sym,
                    "users": sorted(info["users"]),
                    "archs": sorted({a for a, _r in missing_items}),
                    "reason": reasons[0] if len(reasons) == 1 else ",".join(reasons),
                }
                if info["strong_any"]:
                    summary["missing_strong"].append(item)
                else:
                    summary["missing_weak"].append(item)
            else:
                summary["satisfied"] += 1
        summary["export_origins"] = sorted(origins)

        # Arch availability for system library.
        if category == "system" and index and summary.get("darling_path"):
            needed_arches = set()
            for _sym, info in syms.items():
                needed_arches |= info["archs"]
            if not needed_arches:
                needed_arches = {s.get("arch") for s in slices}
            available = {}
            statuses = {}
            for arch in sorted(needed_arches):
                st, _sl, _detail = index.slice_status(lib, arch)
                statuses[arch] = st
                available[arch] = (st == "ok")
            summary["darling_arch_available"] = available
            if all(st == "ok" for st in statuses.values()):
                if summary["missing_strong"] or summary["missing_weak"]:
                    summary["status"] = "incomplete"
                    summary["darling_status"] = "ok"
                else:
                    summary["status"] = "ok"
                    summary["darling_status"] = "ok"
            elif any(st == "parse_error" for st in statuses.values()):
                summary["status"] = "parse_error"
                summary["darling_status"] = "parse_error"
            elif any(st == "arch_missing" for st in statuses.values()):
                summary["status"] = "arch_missing"
                summary["darling_status"] = "arch_missing"
            else:
                summary["status"] = "missing"
                summary["darling_status"] = "missing_file"
        elif category == "system" and summary.get("status") != "missing":
            summary["status"] = "missing"
        elif category == "system":
            summary["darling_status"] = "missing_file"

        # Bundle library status refinement.
        if category in ("bundle", "bundle_or_other", "external"):
            if summary["status"] != "bundle_unresolved":
                if summary["missing_strong"] or summary["missing_weak"]:
                    reasons = {i.get("reason") for i in summary["missing_strong"] + summary["missing_weak"]}
                    if "bundle_unresolved" in reasons or "bundle_arch_missing" in reasons:
                        summary["status"] = "bundle_unresolved" if "bundle_unresolved" in reasons else "arch_missing"
                    else:
                        summary["status"] = "incomplete"
                else:
                    summary["status"] = "ok"
        libraries.append(summary)

    def lib_sort_key(r):
        return (r["status"] == "ok", r["status"] in ("bundle", "special"),
                -len(r["missing_strong"]), -len(r["missing_weak"]), r["install_name"])
    libraries.sort(key=lib_sort_key)

    # Dependency closure from the main executable (direct + recursive).
    def compute_closure():
        closure = {"main_executable": main_exe_rel, "direct": [], "recursive": [],
                   "depths": {}, "unresolved": [], "load_types": {}}
        if not main_exe_abs:
            return closure
        exe_slices = abs_slices.get(main_exe_abs, [])
        if not exe_slices:
            return closure
        arch = exe_slices[0].get("arch", "?")
        exe_s = exe_slices[0]
        direct_names = [d["install_name"] for d in exe_s.get("dylibs", [])]
        closure["direct"] = direct_names
        queue = deque()
        for d in exe_s.get("dylibs", []):
            queue.append((d["install_name"], 1, d))
            closure["load_types"].setdefault(d["install_name"], set()).add(d["load_type"])
        seen = set()
        unresolved = set()
        while queue:
            name, depth, dep = queue.popleft()
            if name in seen:
                continue
            seen.add(name)
            closure["depths"][name] = min(closure["depths"].get(name, depth), depth)
            if depth > 32:
                continue
            child_s = None
            if is_system_library(name) and index:
                st, sl, _detail = index.slice_status(name, arch)
                if st == "ok":
                    child_s = sl
                else:
                    unresolved.add(name)
            elif dep.get("resolved_path"):
                child_s = slice_by_key.get((dep["resolved_path"], arch))
            if child_s is not None:
                for cd in child_s.get("dylibs", []):
                    cname = cd["install_name"]
                    closure["load_types"].setdefault(cname, set()).add(cd["load_type"])
                    if cname not in seen:
                        # For bundle deps use resolved path from child if available
                        queue.append((cname, depth + 1, cd))
            else:
                if not is_system_library(name) and not name.startswith("@"):
                    unresolved.add(name)
        closure["recursive"] = sorted(seen)
        closure["unresolved"] = sorted(unresolved)
        closure["load_types"] = {k: sorted(v) for k, v in closure["load_types"].items()}
        return closure

    dependency_closure = compute_closure()

    # Unresolved dependency list (bundle resolution failures).
    unresolved_deps_list = []
    for lib, u in sorted(unresolved_deps.items()):
        unresolved_deps_list.append({
            "install_name": lib,
            "users": sorted(u["users"]),
            "archs": sorted(u["archs"]),
            "resolved_status": u["resolved_status"],
            "candidates_tried": u["candidates_tried"][:20],
        })

    # Global summary.
    arch_count = defaultdict(int)
    for s in slices:
        arch_count[s.get("arch", "?")] += 1
    imports_total = sum(len(s.get("imports", [])) for s in slices)
    imports_ok = imports_missing_strong = imports_missing_weak = imports_unknown = 0
    imports_parse_errors = imports_arch_missing = imports_bundle_unresolved = 0
    for s in slices:
        for imp in s.get("imports", []):
            st = imp.get("status", "unknown")
            if st == "ok":
                imports_ok += 1
            elif st in ("library_missing", "symbol_missing"):
                if imp.get("weak"):
                    imports_missing_weak += 1
                else:
                    imports_missing_strong += 1
            else:
                imports_unknown += 1
                if st == "library_parse_error":
                    imports_parse_errors += 1
                elif st in ("library_arch_missing", "bundle_arch_missing"):
                    imports_arch_missing += 1
                elif st == "bundle_unresolved":
                    imports_bundle_unresolved += 1

    files_with_parse_errors = len({e.get("path") for e in errors if e.get("path")})
    unsupported_all = sorted({u for s in slices for u in s.get("unsupported", [])})

    summary = {
        "files_scanned": len({s.get("path") for s in slices}),
        "macho_slices": len(slices),
        "architectures": dict(sorted(arch_count.items())),
        "libraries_total": len(libraries),
        "libraries_present": sum(1 for l in libraries if l["present"] is True),
        "libraries_missing": sum(1 for l in libraries if l["status"] == "missing"),
        "libraries_incomplete": sum(1 for l in libraries if l["status"] == "incomplete"),
        "libraries_ok": sum(1 for l in libraries if l["status"] == "ok"),
        "libraries_bundle": sum(1 for l in libraries if l["category"] == "bundle"),
        "libraries_bundle_unknown": sum(1 for l in libraries if l["status"] == "bundle_unresolved"),
        "libraries_parse_error": sum(1 for l in libraries if l["status"] == "parse_error"),
        "libraries_arch_missing": sum(1 for l in libraries if l["status"] == "arch_missing"),
        "imports_total": imports_total,
        "imports_satisfied": imports_ok,
        "imports_missing_strong": imports_missing_strong,
        "imports_missing_weak": imports_missing_weak,
        "imports_unknown": imports_unknown,
        "imports_parse_errors": imports_parse_errors,
        "imports_arch_missing": imports_arch_missing,
        "imports_bundle_unresolved": imports_bundle_unresolved,
        "parse_failures": len(errors),
        "files_with_parse_errors": files_with_parse_errors,
        "unsupported_features": unsupported_all,
        "errors": len(errors),
        "bundle_unresolved_dependencies": len(unresolved_deps_list),
        "main_executable": main_exe_rel,
        "bundle_identifier": main_bundle.get("identifier") if main_bundle else None,
        "dependency_closure_direct": len(dependency_closure["direct"]),
        "dependency_closure_recursive": len(dependency_closure["recursive"]),
    }

    out_files = []
    for s in slices:
        fs = dict(s)
        # Keep the schema v2 output independent of the native startup checks.
        for key in ("fat_offset", "fat_size", "load_commands", "entryoff", "weak_bind_size", "export_flags"):
            fs.pop(key, None)
        out_files.append(fs)

    report = {
        "schema": SCHEMA,
        "tool": "macho_scan.py",
        "tool_version": TOOL_VERSION,
        "generated_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "target": os.path.abspath(target),
        "arch_filter": sorted(arch_filter) if arch_filter else ["all"],
        "darling_root": root,
        "bundle": main_bundle,
        "bundles": bundles,
        "summary": summary,
        "dependency_closure": dependency_closure,
        "unresolved_dependencies": unresolved_deps_list,
        "files": out_files,
        "libraries": libraries,
        "errors": errors,
    }
    return report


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
                f"cputype={s.get('cputype')};two_level={s.get('two_level')};"
                f"role={s.get('role', '')};parse_status={s.get('parse_status', '')};"
                f"chained_fixups={s.get('has_chained_fixups', False)}")
            for d in s.get("dylibs", []):
                detail = f"ordinal={d.get('ordinal', '')};resolved_status={d.get('resolved_status', '')}"
                if d.get("resolved_path"):
                    detail += f";resolved_path={d['resolved_path']}"
                if d.get("resolved_via"):
                    detail += f";resolved_via={d['resolved_via']}"
                if d.get("rpath_used"):
                    detail += f";rpath_used={d['rpath_used']}"
                row("dylib", rel, arch, d["install_name"], "", d["load_type"], "", detail)
            for rp in s.get("rpaths", []):
                row("rpath", rel, arch, rp, "", "LC_RPATH", "", "")
            for imp in s.get("imports", []):
                detail = f"ordinal={imp.get('ordinal', '')};source={imp.get('source', '')}"
                if imp.get("darling_origin"):
                    detail += f";origin={imp['darling_origin']}"
                if imp.get("darling_via"):
                    detail += f";via={'/'.join(imp['darling_via'])}"
                if imp.get("objc_kind"):
                    detail += f";objc_kind={imp['objc_kind']};objc_name={imp['objc_name']}"
                row("import", rel, arch, imp.get("library", ""), imp.get("symbol", ""),
                    imp.get("ref_kind", ""), imp.get("status", ""), detail)
            for e in s.get("exports", []):
                detail = ""
                if e.get("kind") == "reexport":
                    detail = f"reexport_library={e.get('reexport_library', '')};" \
                             f"reexport_name={e.get('reexport_name', '')}"
                if e.get("objc_kind"):
                    detail += f";objc_kind={e['objc_kind']};objc_name={e['objc_name']}"
                row("export", rel, arch, s.get("install_name", ""), e["symbol"],
                    e.get("kind", ""), "", detail)
        for lib in report["libraries"]:
            detail = (f"imports={lib['imports_total']};satisfied={lib['satisfied']};"
                      f"missing_strong={len(lib['missing_strong'])};"
                      f"missing_weak={len(lib['missing_weak'])};"
                      f"users={len(lib['users'])};"
                      f"users_startup={len(lib.get('users_startup', []))};"
                      f"load_types={','.join(lib['load_types'])};category={lib['category']}")
            if lib.get("darling_path"):
                detail += f";darling_path={lib['darling_path']}"
            if lib.get("bundle_path"):
                detail += f";bundle_path={lib['bundle_path']}"
            row("library", "", "", lib["install_name"], "", lib["category"],
                lib["status"], detail)
            for item in lib["missing_strong"]:
                row("missing", ",".join(item["users"]), ",".join(item["archs"]),
                    lib["install_name"], item["symbol"], "strong", lib["status"],
                    f"users={len(item['users'])};reason={item.get('reason', '')}")
            for item in lib["missing_weak"]:
                row("missing", ",".join(item["users"]), ",".join(item["archs"]),
                    lib["install_name"], item["symbol"], "weak", lib["status"],
                    f"users={len(item['users'])};reason={item.get('reason', '')}")
        for u in report.get("unresolved_dependencies", []):
            row("unresolved_dep", ",".join(u["users"]), ",".join(u["archs"]),
                u["install_name"], "", u["resolved_status"], "",
                f"candidates={','.join(u['candidates_tried'][:5])}")


def write_tsv_libraries(report: dict, path: str):
    cols = ["library", "category", "status", "present", "framework", "load_types", "users",
            "users_startup", "imports_total", "satisfied", "missing_strong", "missing_weak",
            "darling_path", "export_origins"]
    with open(path, "w", encoding="utf-8") as f:
        f.write("\t".join(cols) + "\n")
        for lib in report["libraries"]:
            vals = [
                lib["install_name"], lib["category"], lib["status"],
                "" if lib["present"] is None else ("yes" if lib["present"] else "no"),
                lib.get("framework") or "",
                ",".join(lib["load_types"]), ",".join(lib["users"]),
                ",".join(lib.get("users_startup", [])),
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
        if report.get("bundle"):
            b = report["bundle"]
            print(f"bundle: {b.get('identifier')} name={b.get('name')} "
                  f"version={b.get('short_version')} min_os={b.get('minimum_os')} "
                  f"executable={b.get('executable')}")
        print(f"Mach-O slices: {s['macho_slices']} from {s['files_scanned']} files; "
              f"architectures: {s['architectures']}")
        print(f"libraries: {s['libraries_total']} total, {s['libraries_present']} present in Darling, "
              f"{s['libraries_missing']} missing, {s['libraries_incomplete']} incomplete, "
              f"{s['libraries_ok']} fully satisfied, {s['libraries_bundle']} bundle, "
              f"{s['libraries_parse_error']} parse_error, {s['libraries_arch_missing']} arch_missing")
        print(f"imports: {s['imports_total']} total, {s['imports_satisfied']} satisfied, "
              f"{s['imports_missing_strong']} missing strong, "
              f"{s['imports_missing_weak']} missing weak, {s['imports_unknown']} unknown "
              f"(parse_errors={s['imports_parse_errors']}, arch_missing={s['imports_arch_missing']}, "
              f"bundle_unresolved={s['imports_bundle_unresolved']})")
        print(f"parse failures: {s['parse_failures']} (files={s['files_with_parse_errors']}); "
              f"unsupported: {s['unsupported_features']}")
        if s.get("main_executable"):
            print(f"main executable: {s['main_executable']}; "
                  f"direct deps={s['dependency_closure_direct']}, "
                  f"recursive deps={s['dependency_closure_recursive']}")
        for lib in report["libraries"]:
            if lib["status"] == "ok":
                continue
            if lib["category"] in ("special",) and lib["status"] == "special":
                continue
            ms, mw = len(lib["missing_strong"]), len(lib["missing_weak"])
            if lib["status"] == "bundle_unresolved" and not ms and not mw:
                continue
            print(f"  [{lib['status']:13s}] {lib['install_name']} "
                  f"(users={len(lib['users'])}, startup={len(lib.get('users_startup', []))}, "
                  f"imports={lib['imports_total']}, missing strong={ms}, weak={mw})")
            for item in lib["missing_strong"][:8]:
                print(f"      strong {item['symbol']}  ({item['users'][0]}"
                      + (f", +{len(item['users'])-1}" if len(item['users']) > 1 else "")
                      + (f", {item.get('reason')}" if item.get('reason') else "") + ")")
            for item in lib["missing_weak"][:4]:
                print(f"      weak   {item['symbol']}  ({item['users'][0]})")
        for u in report.get("unresolved_dependencies", [])[:10]:
            print(f"  [unresolved] {u['install_name']} ({u['resolved_status']}, "
                  f"users={len(u['users'])})")
    if a.json_path:
        return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
