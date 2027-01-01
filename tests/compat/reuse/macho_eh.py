#!/usr/bin/env python3
"""Pure-Python 64-bit Mach-O / ELF section and .eh_frame CIE/FDE format parser.

Static format analysis only: never executes guest bytes or registers unrelocated FDEs.
"""
from __future__ import annotations

import struct
from pathlib import Path

LC_NAMES = {
    0x1: "LC_SEGMENT", 0x2: "LC_SYMTAB", 0xB: "LC_DYSYMTAB", 0xC: "LC_LOAD_DYLIB",
    0x19: "LC_SEGMENT_64", 0x22: "LC_DYLD_INFO", 0x80000022: "LC_DYLD_INFO_ONLY",
    0x24: "LC_VERSION_MIN_MACOSX", 0x26: "LC_FUNCTION_STARTS", 0x29: "LC_DATA_IN_CODE",
    0x1D: "LC_CODE_SIGNATURE", 0x32: "LC_BUILD_VERSION", 0x80000028: "LC_MAIN",
    0x80000033: "LC_DYLD_EXPORTS_TRIE", 0x1C: "LC_RPATH", 0xD: "LC_ID_DYLIB",
    0x1B: "LC_UUID", 0xE: "LC_LOAD_DYLINKER",
}
SECT_TYPES = {
    0x0: "S_REGULAR", 0x2: "S_CSTRING_LITERALS", 0x9: "S_MOD_INIT_FUNC_POINTERS",
    0xA: "S_MOD_TERM_FUNC_POINTERS", 0x11: "S_THREAD_LOCAL_REGULAR",
    0x16: "S_INIT_FUNC_OFFSETS",
}


def _cstr(buf: bytes, off: int, maxlen: int = 256) -> str:
    end = buf.find(b"\x00", off, min(len(buf), off + maxlen))
    if end < 0:
        end = min(len(buf), off + maxlen)
    return buf[off:end].decode("utf-8", errors="replace")


def uleb(data: bytes, pos: int) -> tuple[int, int]:
    result = 0
    shift = 0
    while pos < len(data) and shift < 70:
        b = data[pos]
        pos += 1
        result |= (b & 0x7F) << shift
        if (b & 0x80) == 0:
            return result, pos
        shift += 7
    raise ValueError("uleb128 overrun")


def sleb(data: bytes, pos: int) -> tuple[int, int]:
    result = 0
    shift = 0
    while pos < len(data) and shift < 70:
        b = data[pos]
        pos += 1
        result |= (b & 0x7F) << shift
        shift += 7
        if (b & 0x80) == 0:
            if b & 0x40:
                result |= -(1 << shift)
            return result, pos
    raise ValueError("sleb128 overrun")


def enc_desc(enc: int) -> str:
    if enc == 0xFF:
        return "DW_EH_PE_omit(0xff)"
    low = {0x00: "absptr", 0x01: "uleb128", 0x02: "udata2", 0x03: "udata4", 0x04: "udata8",
           0x09: "sleb128", 0x0A: "sdata2", 0x0B: "sdata4", 0x0C: "sdata8"}.get(enc & 0x0F, f"low0x{enc & 0xf:x}")
    app = enc & 0x70
    app_s = {0x00: "absptr", 0x10: "pcrel", 0x20: "textrel", 0x30: "datarel", 0x40: "funcrel", 0x50: "aligned"}.get(app, f"app0x{app:x}")
    ind = "|indirect" if (enc & 0x80) else ""
    return f"{app_s}|{low}{ind}(0x{enc:02x})"


def decode_val(data: bytes, pos: int, enc: int, sec_vaddr: int, pos_in_sec: int) -> tuple[int | None, int, int | None]:
    """Return (raw_value, next_pos, computed_address_or_None)."""
    if enc == 0xFF:
        return None, pos, None
    low = enc & 0x0F
    start_pos = pos
    signed = False
    if low == 0x00:
        val = struct.unpack_from("<Q", data, pos)[0]
        pos += 8
    elif low == 0x01:
        val, pos = uleb(data, pos)
    elif low == 0x02:
        val = struct.unpack_from("<H", data, pos)[0]
        pos += 2
    elif low == 0x03:
        val = struct.unpack_from("<I", data, pos)[0]
        pos += 4
    elif low == 0x04:
        val = struct.unpack_from("<Q", data, pos)[0]
        pos += 8
    elif low == 0x09:
        val, pos = sleb(data, pos)
    elif low == 0x0A:
        val = struct.unpack_from("<h", data, pos)[0]
        pos += 2
        signed = True
    elif low == 0x0B:
        val = struct.unpack_from("<i", data, pos)[0]
        pos += 4
        signed = True
    elif low == 0x0C:
        val = struct.unpack_from("<q", data, pos)[0]
        pos += 8
        signed = True
    else:
        raise ValueError(f"unsupported DW_EH_PE format 0x{low:x}")
    computed = None
    app = enc & 0x70
    if app == 0x10:  # pcrel: base is address of the encoded value field itself
        computed = sec_vaddr + pos_in_sec + val
    elif app == 0x00 and not (enc & 0x80):
        computed = val
    elif app == 0x00 and (enc & 0x80):
        computed = val  # indirect slot address before indirection
    _ = start_pos, signed
    return val, pos, computed


def parse_eh_frame_bytes(eh: bytes, sec_vaddr: int) -> dict:
    pos = 0
    cies: dict[int, dict] = {}
    fdes: list[dict] = []
    errors: list[str] = []
    while pos + 4 <= len(eh):
        if len(cies) + len(fdes) > 20000:
            errors.append("entry limit exceeded")
            break
        length = struct.unpack_from("<I", eh, pos)[0]
        if length == 0:
            break
        if length == 0xFFFFFFFF:
            errors.append(f"DWARF64 length at offset {pos} unsupported by parser")
            break
        entry_end = pos + 4 + length
        if entry_end > len(eh) or length < 8:
            errors.append(f"bad entry length {length} at offset {pos} (section size {len(eh)})")
            break
        cie_id_or_off = struct.unpack_from("<I", eh, pos + 4)[0]
        if cie_id_or_off == 0:  # CIE in .eh_frame
            try:
                ver = eh[pos + 8]
                aug_end_nul = eh.index(b"\x00", pos + 9, entry_end)
                aug = eh[pos + 9:aug_end_nul].decode("ascii", errors="replace")
                p = aug_end_nul + 1
                code_align, p = uleb(eh, p)
                data_align, p = sleb(eh, p)
                if ver == 3:
                    ra_reg, p = uleb(eh, p)
                else:
                    ra_reg = eh[p]
                    p += 1
                pers_enc = None
                pers_raw = pers_comp = None
                lsda_enc = None
                fde_enc = None
                if aug.startswith("z"):
                    aug_len, p_after_len = uleb(eh, p)
                    aug_data_end = p_after_len + aug_len
                    if aug_data_end > entry_end:
                        raise ValueError("augmentation data past entry end")
                    p = p_after_len
                    for ch in aug[1:]:
                        if ch == "P":
                            pers_enc = eh[p]
                            p += 1
                            pers_raw, p, pers_comp = decode_val(eh, p, pers_enc, sec_vaddr, p)
                        elif ch == "L":
                            lsda_enc = eh[p]
                            p += 1
                        elif ch == "R":
                            fde_enc = eh[p]
                            p += 1
                        elif ch == "B":
                            pass  # signal frame marker, no extra bytes
                        elif ch == "S":
                            pass
                        else:
                            errors.append(f"CIE {pos}: unknown aug letter {ch!r}")
                    p = aug_data_end
                cies[pos] = {
                    "offset": pos, "version": ver, "augmentation": aug,
                    "code_align": code_align, "data_align": data_align, "ra_reg": ra_reg,
                    "personality_enc": pers_enc,
                    "personality_enc_desc": enc_desc(pers_enc) if pers_enc is not None else None,
                    "personality_raw": pers_raw, "personality_computed": pers_comp,
                    "lsda_enc": lsda_enc,
                    "lsda_enc_desc": enc_desc(lsda_enc) if lsda_enc is not None else None,
                    "fde_pointer_enc": fde_enc,
                    "fde_pointer_enc_desc": enc_desc(fde_enc) if fde_enc is not None else None,
                    "entry_size": entry_end - pos,
                }
            except Exception as exc:
                errors.append(f"CIE at {pos} parse error: {exc}")
        else:  # FDE
            try:
                cie_field_pos = pos + 4
                cie_off = cie_field_pos - cie_id_or_off
                cie = cies.get(cie_off)
                if cie is None:
                    errors.append(f"FDE at {pos}: CIE pointer to {cie_off} not found")
                else:
                    p = pos + 8
                    init_raw, p_init_end, init_comp = decode_val(
                        eh, p, cie["fde_pointer_enc"] if cie["fde_pointer_enc"] is not None else 0xFF,
                        sec_vaddr, p)
                    p = p_init_end
                    # FDE range: format bits only (no application-relative / indirect flags)
                    range_enc = (cie["fde_pointer_enc"] or 0) & 0x0F
                    range_val, p_range_end, _ = decode_val(eh, p, range_enc, 0, 0)
                    p = p_range_end
                    lsda_raw = lsda_comp = None
                    has_lsda = False
                    if cie["augmentation"].startswith("z"):
                        aug_data_len, p_after_aug_len = uleb(eh, p)
                        fde_aug_end = p_after_aug_len + aug_data_len
                        if cie.get("lsda_enc") is not None and cie["lsda_enc"] != 0xFF and aug_data_len > 0:
                            lsda_raw, _, lsda_comp = decode_val(
                                eh, p_after_aug_len, cie["lsda_enc"], sec_vaddr, p_after_aug_len)
                            has_lsda = True
                        p = fde_aug_end
                    fdes.append({
                        "fde_offset": pos,
                        "cie_offset": cie_off,
                        "cie_augmentation": cie["augmentation"],
                        "initial_location_raw": init_raw,
                        "initial_location_raw_signed": (init_raw - (1 << 64)) if (init_raw is not None and init_raw >= (1 << 63)) else init_raw,
                        "initial_location_computed": init_comp,
                        "range": range_val,
                        "lsda_present": has_lsda,
                        "lsda_computed": lsda_comp,
                        "fde_size": entry_end - pos,
                        "bytes_consumed_before_lsda_check": p - pos,
                    })
            except Exception as exc:
                errors.append(f"FDE at {pos} parse error: {exc}")
        pos = entry_end
    return {"cie_count": len(cies), "fde_count": len(fdes), "error_count": len(errors),
            "errors": errors[:20], "cies": list(cies.values()), "fdes": fdes}


def parse_macho64(path: Path, dump_section_names: tuple[str, ...] = ("__eh_frame", "__compact_unwind", "__unwind_info", "__cfstring")) -> dict:
    buf = Path(path).read_bytes()
    magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags = struct.unpack_from("<IiiIIII", buf, 0)
    if magic != 0xFEEDFACF:
        raise ValueError(f"{path}: not a 64-bit Mach-O (magic=0x{magic:x})")
    off = 32
    sections = []
    symtab_info = None
    lc_list = []
    dylib_names = []
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", buf, off)
        if cmdsize < 8:
            raise ValueError(f"invalid cmdsize {cmdsize} at {off}")
        lc_list.append(LC_NAMES.get(cmd, f"LC_0x{cmd:x}"))
        if cmd == 0x2:  # LC_SYMTAB
            symoff, nsyms, stroff, strsize = struct.unpack_from("<IIII", buf, off + 8)
            symtab_info = (symoff, nsyms, stroff, strsize)
        elif cmd == 0xC:  # LC_LOAD_DYLIB
            name_off = struct.unpack_from("<I", buf, off + 8)[0]
            dylib_names.append(_cstr(buf, off + name_off))
        elif cmd == 0x19:  # LC_SEGMENT_64
            segname = buf[off + 8:off + 24].split(b"\0")[0].decode()
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<QQQQ", buf, off + 24)
            maxprot, initprot, nsects, sflags = struct.unpack_from("<IIII", buf, off + 56)
            soff = off + 72
            for s_i in range(nsects):
                sb = soff + s_i * 80
                sectname = buf[sb:sb + 16].split(b"\0")[0].decode()
                ssegname = buf[sb + 16:sb + 32].split(b"\0")[0].decode()
                addr, size = struct.unpack_from("<QQ", buf, sb + 32)
                offset, align, reloff, nreloc, sft = struct.unpack_from("<IIIII", buf, sb + 48)
                sections.append({
                    "seg": ssegname, "sect": sectname, "addr": addr, "size": size,
                    "offset": offset, "align": align, "reloff": reloff, "nreloc": nreloc,
                    "flags": sft, "type": SECT_TYPES.get(sft & 0xFF, f"type_0x{sft & 0xff:x}"),
                    "file_present": not ((sft & 0xFF) in (0x1, 0xC, 0x12)),  # S_ZEROFILL etc.
                })
        off += cmdsize

    syms = []
    sym_by_index = {}
    if symtab_info:
        symoff, nsyms, stroff, strsize = symtab_info
        for j in range(nsyms):
            so = symoff + j * 16
            n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from("<IBBHQ", buf, so)
            name = _cstr(buf, stroff + n_strx, strsize) if n_strx < strsize else ""
            entry = {"index": j, "name": name, "type": n_type, "sect": n_sect, "value": n_value}
            syms.append(entry)
            sym_by_index[j] = entry

    sec_by_ordinal = {i + 1: s for i, s in enumerate(sections)}

    def read_relocs(sec: dict) -> list[dict]:
        rels = []
        for k in range(sec["nreloc"]):
            r_addr, r_word = struct.unpack_from("<II", buf, sec["reloff"] + k * 8)
            sym_idx = r_word & 0x00FFFFFF
            pcrel = (r_word >> 24) & 1
            length = (r_word >> 25) & 3
            ext = (r_word >> 27) & 1
            rtype = (r_word >> 28) & 0xF
            target = sym_by_index.get(sym_idx, {}).get("name") if ext else f"section:{sec_by_ordinal.get(sym_idx, {}).get('sect', sym_idx)}"
            rels.append({"r_address": r_addr, "target": target, "pcrel": pcrel, "length_log2": length,
                         "extern": ext, "r_type": rtype})
        return rels

    dumped = {}
    eh_parsed = None
    for sec in sections:
        key = f"{sec['seg']},{sec['sect']}"
        if sec["sect"] in dump_section_names and sec["file_present"] and sec["offset"] + sec["size"] <= len(buf):
            raw = buf[sec["offset"]:sec["offset"] + sec["size"]]
            dumped[key] = raw
        if sec["sect"] == "__eh_frame":
            eh_relocs = read_relocs(sec) if sec["nreloc"] else []
            eh_parsed = parse_eh_frame_bytes(buf[sec["offset"]:sec["offset"] + sec["size"]], sec["addr"])
            # attach section-relative reloc targets into FDE entries for unlinked .o inspection
            for f in eh_parsed["fdes"]:
                rel_hits = [r for r in eh_relocs if f["fde_offset"] <= r["r_address"] < f["fde_offset"] + f["fde_size"]]
                f["relocations"] = rel_hits
            eh_parsed["relocations_count"] = len(eh_relocs)
            eh_parsed["relocations_sample"] = eh_relocs[:12]

    unwind_header = None
    unw_sec = next((s for s in sections if s["sect"] == "__unwind_info" and s["file_present"]), None)
    if unw_sec and unw_sec["size"] >= 28 and unw_sec["offset"] + 28 <= len(buf):
        vals = struct.unpack_from("<7I", buf, unw_sec["offset"])
        unwind_header = {
            "version": vals[0],
            "commonEncodingsArraySectionOffset": vals[1],
            "commonEncodingsArrayCount": vals[2],
            "personalityArraySectionOffset": vals[3],
            "personalityArrayCount": vals[4],
            "indexSectionOffset": vals[5],
            "indexCount": vals[6],
        }

    return {
        "path": str(path), "filetype": filetype, "ncmds": ncmds, "flags_hex": hex(flags),
        "load_commands": lc_list, "load_dylib_names": dylib_names,
        "sections": [{k: v for k, v in s.items() if k != "offset"} | {"file_offset": s["offset"]} for s in sections],
        "section_names": [s["sect"] for s in sections],
        "symbols_count": len(syms),
        "symbols_interesting": [s["name"] for s in syms if any(k in s["name"] for k in ("OBJC", "msgSend", "eh_frame", "Znwm", "cxa", "d9_sz_"))],
        "eh_frame": eh_parsed,
        "unwind_info_header": unwind_header,
        "_raw_sections": {k: len(v) for k, v in dumped.items()},
    }


def parse_elf_eh_frame(path: Path) -> dict:
    buf = Path(path).read_bytes()
    if buf[:4] != b"\x7fELF":
        raise ValueError(f"{path} not ELF")
    e_shoff = struct.unpack_from("<Q", buf, 0x28)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", buf, 0x3A)
    shs = []
    for i in range(e_shnum):
        so = e_shoff + i * e_shentsize
        sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_addralign, sh_entsize = struct.unpack_from(
            "<IIQQQQIIQQ", buf, so)
        shs.append(dict(name_off=sh_name, type=sh_type, addr=sh_addr, offset=sh_offset, size=sh_size, link=sh_link, entsize=sh_entsize))
    strtab_off = shs[e_shstrndx]["offset"]
    for s in shs:
        s["name"] = _cstr(buf, strtab_off + s["name_off"])
    eh = next((s for s in shs if s["name"] == ".eh_frame"), None)
    parsed = parse_eh_frame_bytes(buf[eh["offset"]:eh["offset"] + eh["size"]], eh["addr"]) if eh else {"error": "no .eh_frame"}
    return {"section_present": eh is not None, "eh_frame": parsed}
