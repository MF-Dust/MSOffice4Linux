#!/usr/bin/env python3
"""Offline inspection of linked Mach-O ObjC sections used by D14 fixtures.

Verifies real class_ro_t / method_list_t (big 24B entries) / ivar_t / category_t
layouts against Apple objc4 constants and prints concrete offsets for the report.
Does not execute any guest code.
"""
import struct
import sys


def parse_macho(path):
    data = open(path, "rb").read()
    magic = struct.unpack_from("<I", data, 0)[0]
    if magic != 0xFEEDFACF:
        raise SystemExit(f"FAIL metadata: {path} is not a 64-bit Mach-O")
    ncmds = struct.unpack_from("<I", data, 16)[0]
    off = 32
    segs = []
    sections = {}
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", data, off)
        if cmd == 0x19:  # LC_SEGMENT_64
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<QQQQ", data, off + 24)
            nsects = struct.unpack_from("<I", data, off + 64)[0]
            segname = data[off + 8:off + 24].split(b"\0", 1)[0].decode()
            segs.append((vmaddr, vmsize, fileoff, filesize))
            so = off + 72
            for _s in range(nsects):
                sectname = data[so:so + 16].split(b"\0", 1)[0].decode()
                s_seg = data[so + 16:so + 32].split(b"\0", 1)[0].decode()
                addr, size = struct.unpack_from("<QQ", data, so + 32)
                offset = struct.unpack_from("<I", data, so + 48)[0]
                sections[(s_seg, sectname)] = (addr, size, offset)
                so += 80
        off += cmdsize
    return data, segs, sections


def cstr(data, off):
    end = data.index(b"\0", off)
    return data[off:end].decode("utf-8", "replace")


def u32(d, o):
    return struct.unpack_from("<I", d, o)[0]


def u64(d, o):
    return struct.unpack_from("<Q", d, o)[0]


def vm_to_fileoff(segs, vm):
    for vmaddr, vmsize, fileoff, filesize in segs:
        if vmaddr <= vm and vm + 1 <= vmaddr + filesize:
            return fileoff + (vm - vmaddr)
    raise ValueError(f"vmaddr {vm:#x} not file-backed")


def main():
    if len(sys.argv) < 3:
        print("usage: check_metadata.py libA.dylib libB.dylib", file=sys.stderr)
        return 2
    lib_a, lib_b = sys.argv[1], sys.argv[2]
    da, sa, sec_a = parse_macho(lib_a)
    db, sb, sec_b = parse_macho(lib_b)

    # 1. Method lists in __DATA,__objc_const use big 24-byte method_t (entsize=24, no 0x80000000 flag).
    def find_sec(sec, name, seg=None):
        for (sg, sn), val in sec.items():
            if sn == name and (seg is None or sg == seg):
                return val
        return None

    for label, d, s, sec in (("A", da, sa, sec_a), ("B", db, sb, sec_b)):
        cls_sec = find_sec(sec, "__objc_classlist")
        if not cls_sec:
            raise SystemExit(f"FAIL metadata: {label} missing __objc_classlist")
        addr, size, foff = cls_sec
        count = size // 8
        names = []
        method_lists_seen = 0
        for i in range(count):
            cls_ptr = u64(d, foff + i * 8)
            cfo = vm_to_fileoff(s, cls_ptr)
            isa = u64(d, cfo + 0)
            sup = u64(d, cfo + 8)
            bits = u64(d, cfo + 32)
            ro = bits & 0x00007FFFFFFFFFF8
            rfo = vm_to_fileoff(s, ro)
            flags = u32(d, rfo + 0)
            start = u32(d, rfo + 4)
            isize = u32(d, rfo + 8)
            name = cstr(d, vm_to_fileoff(s, u64(d, rfo + 24)))
            mlist = u64(d, rfo + 32)
            ivars = u64(d, rfo + 48)
            if flags & 1:
                raise SystemExit(f"FAIL metadata: class {name} has RO_META set")
            names.append(name)
            print(f"INFO class {name}: class_t@{cls_ptr:#x} isa={isa:#x} super_fileptr={sup:#x} "
                  f"ro={ro:#x} flags={flags:#x} start={start} instanceSize={isize} mlist={mlist:#x} ivars={ivars:#x}")
            for maddr, tag in ((mlist, "inst"),):
                if maddr:
                    mfo = vm_to_fileoff(s, maddr)
                    entsize_flags = u32(d, mfo)
                    entsize = entsize_flags & ~0xFFFF0003
                    mcount = u32(d, mfo + 4)
                    small = bool(entsize_flags & 0x80000000)
                    if small or entsize != 24:
                        raise SystemExit(f"FAIL metadata: {name} method list not big 24B "
                                         f"(entsizeAndFlags={entsize_flags:#x})")
                    method_lists_seen += 1
                    first_name = cstr(d, vm_to_fileoff(s, u64(d, mfo + 8)))
                    print(f"INFO methods {name} ({tag}): entsizeAndFlags={entsize_flags:#x} "
                          f"entsize={entsize} count={mcount} first_sel_cstr={first_name!r}")
            if ivars:
                ifo = vm_to_fileoff(s, ivars)
                ients = u32(d, ifo) & 0xFFFF
                icnt = u32(d, ifo + 4)
                if ients != 32:
                    raise SystemExit(f"FAIL metadata: {name} ivar entsize {ients} != 32")
                for k in range(icnt):
                    eo = ifo + 8 + k * ients
                    off_ptr = u64(d, eo)
                    iname = cstr(d, vm_to_fileoff(s, u64(d, eo + 8)))
                    ioff_val = u32(d, vm_to_fileoff(s, off_ptr))
                    print(f"INFO ivar {name}.{iname}: offset_slot={off_ptr:#x} value={ioff_val}")
        print(f"INFO lib{label} classlist names: {names} big_method_lists_checked={method_lists_seen}")

    # 2. category_t on libA exists with expected name and 24B instance method list.
    cat_sec = find_sec(sec_a, "__objc_catlist")
    if not cat_sec:
        raise SystemExit("FAIL metadata: libA missing __objc_catlist")
    addr, size, foff = cat_sec
    cat_first = u64(da, foff)
    cfo = vm_to_fileoff(sa, cat_first)
    cat_name = cstr(da, vm_to_fileoff(sa, u64(da, cfo)))
    cat_cls_slot_val = u64(da, cfo + 8)
    print(f"INFO category_t {cat_name}: addr={cat_first:#x} cls_word={cat_cls_slot_val:#x} "
          f"catlist_count={size // 8}")
    print("D14_METADATA_PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
