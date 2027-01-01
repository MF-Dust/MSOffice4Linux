#!/usr/bin/env python3
"""Minimal Mach-O 64 header/section patcher and inspector for D9.2 TLS tests.

Only edits test copies generated inside an isolated temporary directory.
"""
import struct
import sys

LC_SEGMENT_64 = 0x19
SECTION_TYPE = 0xFF
MH_HAS_TLV_DESCRIPTORS = 0x00800000


class MachO:
    def __init__(self, path):
        self.path = path
        self.data = bytearray(open(path, "rb").read())
        magic, _, _, _, ncmds, _, flags, _ = struct.unpack_from("<IIIIIIII", self.data, 0)
        if magic != 0xFEEDFACF:
            raise SystemExit("not a 64-bit little-endian Mach-O: " + path)
        self.flags = flags
        self.flags_off = 24
        self.sections = []
        off = 32
        for _ in range(ncmds):
            cmd, cmdsize = struct.unpack_from("<II", self.data, off)
            if cmd == LC_SEGMENT_64:
                seg_vmaddr, _, _, seg_filesize = struct.unpack_from("<QQQQ", self.data, off + 24)
                initprot = struct.unpack_from("<i", self.data, off + 60)[0]
                nsects = struct.unpack_from("<I", self.data, off + 64)[0]
                for i in range(nsects):
                    s = off + 72 + i * 80
                    sectname = bytes(self.data[s:s + 16]).split(b"\0")[0].decode()
                    addr, size = struct.unpack_from("<QQ", self.data, s + 32)
                    file_off, align = struct.unpack_from("<II", self.data, s + 48)
                    flags_val = struct.unpack_from("<I", self.data, s + 64)[0]
                    self.sections.append({
                        "name": sectname,
                        "addr_off": s + 32,
                        "size_off": s + 40,
                        "offset_off": s + 48,
                        "align_off": s + 52,
                        "flags_off": s + 64,
                        "addr": addr,
                        "size": size,
                        "offset": file_off,
                        "align": align,
                        "flags": flags_val,
                        "type": flags_val & SECTION_TYPE,
                        "seg_vmaddr": seg_vmaddr,
                        "seg_filesize": seg_filesize,
                        "initprot_off": off + 60,
                        "initprot": initprot,
                    })
            off += cmdsize

    def save(self, out):
        with open(out, "wb") as f:
            f.write(self.data)

    def first(self, pred):
        for s in self.sections:
            if pred(s):
                return s
        raise SystemExit("requested section not found in " + self.path)

    def template_size(self):
        lo = hi = None
        for s in self.sections:
            if s["type"] in (0x11, 0x12):
                lo = s["addr"] if lo is None else min(lo, s["addr"])
                hi = s["addr"] + s["size"] if hi is None else max(hi, s["addr"] + s["size"])
        return 0 if lo is None else hi - lo


def main():
    mode = sys.argv[1]
    inp = sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 and mode != "inspect" else None
    m = MachO(inp)

    if mode == "inspect":
        has_tls = bool(m.flags & MH_HAS_TLV_DESCRIPTORS)
        types = sorted(set(s["type"] for s in m.sections if 0x11 <= s["type"] <= 0x15))
        desc_count = sum(s["size"] // 24 for s in m.sections if s["type"] == 0x13)
        print(f"has_tlv_flag={int(has_tls)} tls_section_types={types} descriptors={desc_count} "
              f"template_size={m.template_size()}")
        return 0

    if mode == "desc_offset":
        val = int(sys.argv[4], 0)
        sec = m.first(lambda s: s["type"] == 0x13)
        struct.pack_into("<Q", m.data, sec["offset"] + 16, val)
    elif mode == "desc_offset_to_template_size":
        sec = m.first(lambda s: s["type"] == 0x13)
        tsz = m.template_size()
        if tsz == 0:
            raise SystemExit("fixture has zero template size")
        struct.pack_into("<Q", m.data, sec["offset"] + 16, tsz)
    elif mode == "desc_size_add":
        sec = m.first(lambda s: s["type"] == 0x13)
        val = sec["size"] + int(sys.argv[4], 0)
        struct.pack_into("<Q", m.data, sec["size_off"], val)
    elif mode == "desc_size_zero":
        sec = m.first(lambda s: s["type"] == 0x13)
        struct.pack_into("<Q", m.data, sec["size_off"], 0)
    elif mode == "vars_addr_add":
        sec = m.first(lambda s: s["type"] == 0x13)
        struct.pack_into("<Q", m.data, sec["addr_off"], sec["addr"] + int(sys.argv[4], 0))
    elif mode == "data_align":
        sec = m.first(lambda s: s["type"] == 0x11)
        struct.pack_into("<I", m.data, sec["align_off"], int(sys.argv[4], 0))
    elif mode == "data_addr_add":
        sec = m.first(lambda s: s["type"] == 0x11)
        struct.pack_into("<Q", m.data, sec["addr_off"], sec["addr"] + int(sys.argv[4], 0))
    elif mode == "vars_initprot":
        sec = m.first(lambda s: s["type"] == 0x13)
        struct.pack_into("<i", m.data, sec["initprot_off"], int(sys.argv[4], 0))
    elif mode == "section_11_type_to":
        sec = m.first(lambda s: s["type"] == 0x11)
        struct.pack_into("<I", m.data, sec["flags_off"], (sec["flags"] & ~SECTION_TYPE) | int(sys.argv[4], 0))
    elif mode == "header_flags_or":
        new_flags = m.flags | int(sys.argv[4], 0)
        struct.pack_into("<I", m.data, m.flags_off, new_flags)
    else:
        raise SystemExit("unknown patch mode: " + mode)

    m.save(out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
