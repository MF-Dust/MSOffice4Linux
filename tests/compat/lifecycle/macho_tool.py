#!/usr/bin/env python3
"""Minimal Mach-O 64 section inspection/patching for lifecycle tests.

Never executes target binaries; only edits section header fields or pointer
slots of self-built Mach-O fixtures.
"""
import struct
import sys

LC_SEGMENT_64 = 0x19
S_MOD_TERM_FUNC_POINTERS = 0x0A
SECTION_TYPE_MASK = 0xFF


def iter_sections(data):
    ncmds = struct.unpack_from('<I', data, 16)[0]
    off = 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<II', data, off)
        if cmd == LC_SEGMENT_64:
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<QQQQ', data, off + 24)
            nsects = struct.unpack_from('<I', data, off + 64)[0]
            for i in range(nsects):
                s = off + 72 + 80 * i
                sectname = bytes(data[s:s + 16]).split(b'\0', 1)[0].decode()
                segname = bytes(data[s + 16:s + 32]).split(b'\0', 1)[0].decode()
                addr, secsize = struct.unpack_from('<QQ', data, s + 32)
                secoff = struct.unpack_from('<I', data, s + 48)[0]
                flags = struct.unpack_from('<I', data, s + 64)[0]
                yield {
                    'hdr': s, 'sectname': sectname, 'segname': segname,
                    'addr': addr, 'size': secsize, 'offset': secoff, 'flags': flags,
                    'seg_vmaddr': vmaddr, 'seg_fileoff': fileoff, 'seg_filesize': filesize,
                }
        off += size


def find_sections(data, sectname):
    return [s for s in iter_sections(data) if s['sectname'] == sectname]


def term_sections(data):
    return [s for s in iter_sections(data) if (s['flags'] & SECTION_TYPE_MASK) == S_MOD_TERM_FUNC_POINTERS]


def main():
    cmd = sys.argv[1]
    if cmd == 'term-count':
        data = open(sys.argv[2], 'rb').read()
        print(len(term_sections(data)))
    elif cmd == 'section-order':
        data = open(sys.argv[2], 'rb').read()
        for s in term_sections(data):
            print(s['sectname'], s['size'])
    elif cmd == 'patch':
        mode = sys.argv[2]
        src, dst = sys.argv[3], sys.argv[4]
        sectname = sys.argv[5] if len(sys.argv) > 5 else '__mod_term_func'
        data = bytearray(open(src, 'rb').read())
        secs = find_sections(data, sectname)
        if not secs:
            raise SystemExit('section not found: ' + sectname)
        s = secs[0]
        h = s['hdr']
        if mode == 'zero-slot':
            struct.pack_into('<Q', data, s['offset'], 0)
        elif mode == 'size-not-multiple':
            struct.pack_into('<Q', data, h + 40, 12)
        elif mode == 'addr-misaligned':
            # Only vmaddr misaligned: offset/file range stay untouched.
            struct.pack_into('<Q', data, h + 32, s['addr'] + 4)
        elif mode == 'beyond-file':
            delta = s['addr'] - s['seg_vmaddr']
            remain = s['seg_filesize'] - delta
            new_size = (remain // 8 + 2) * 8  # multiple of 8, exceeds segment filesize
            if s['offset'] + new_size > len(data):
                new_size = len(data) - s['offset'] + 8
                new_size = (new_size // 8 + 1) * 8
            struct.pack_into('<Q', data, h + 40, new_size)
        elif mode == 'empty-table':
            struct.pack_into('<Q', data, h + 40, 0)
        elif mode == 'make-term-type':
            struct.pack_into('<I', data, h + 64, (s['flags'] & ~SECTION_TYPE_MASK) | S_MOD_TERM_FUNC_POINTERS)
        else:
            raise SystemExit('unknown mode: ' + mode)
        with open(dst, 'wb') as f:
            f.write(data)
    else:
        raise SystemExit('unknown command: ' + cmd)


if __name__ == '__main__':
    main()
