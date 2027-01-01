#!/usr/bin/env python3
"""Compare SDK vs host public headers and compute LP64 struct layouts independently."""
from __future__ import annotations

import ast
import json
import re
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import SDK  # noqa: E402

SDK_INC = SDK / "usr/include"
HOST_ZLIB_H = Path("/usr/include/zlib.h")
HOST_SQLITE_H = Path("/usr/include/sqlite3.h")
HOST_XML_DIR = Path("/usr/include/libxml2")


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def parse_defines(path: Path) -> dict[str, str]:
    raw = strip_comments(path.read_text(encoding="utf-8", errors="replace"))
    raw = re.sub(r"\\\n", " ", raw)
    out: dict[str, str] = {}
    for line in raw.splitlines():
        m = re.match(r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)(?!\()\s+(.+?)\s*$", line)
        if m:
            out[m.group(1)] = m.group(2).strip()
    return out


_ALLOWED_AST = (ast.Expression, ast.BinOp, ast.UnaryOp, ast.Constant, ast.Name,
                ast.Add, ast.Sub, ast.Mult, ast.FloorDiv, ast.Div, ast.Mod,
                ast.LShift, ast.RShift, ast.BitOr, ast.BitAnd, ast.BitXor,
                ast.Invert, ast.USub, ast.UAdd, ast.Load)


def eval_int_expr(expr: str, defines: dict[str, str], depth: int = 0):
    if depth > 10:
        return None
    expr = re.sub(r"\b(\d+|0x[0-9a-fA-F]+)[uUlL]+\b", r"\1", expr.strip())
    try:
        tree = ast.parse(expr, mode="eval")
    except SyntaxError:
        return None
    for node in ast.walk(tree):
        if not isinstance(node, _ALLOWED_AST):
            return None
    env = {}
    for name in {n.id for n in ast.walk(tree) if isinstance(n, ast.Name)}:
        if name in defines:
            val = eval_int_expr(defines[name], defines, depth + 1)
            if val is not None:
                env[name] = val
            else:
                return None
        else:
            return None
    try:
        return int(eval(compile(tree, "<macro>", "eval"), {"__builtins__": {}}, env))
    except Exception:
        return None


def compare_macro_list(sdk_defs: dict, host_defs: dict, names: list[str]) -> dict:
    rows = {}
    mismatches = []
    for n in names:
        sv_raw = sdk_defs.get(n)
        hv_raw = host_defs.get(n)
        sv = eval_int_expr(sv_raw, sdk_defs) if sv_raw is not None else None
        hv = eval_int_expr(hv_raw, host_defs) if hv_raw is not None else None
        equal = (sv is not None and hv is not None and sv == hv)
        if not equal:
            mismatches.append(n)
        rows[n] = {"sdk_raw": sv_raw, "host_raw": hv_raw, "sdk_int": sv, "host_int": hv, "equal": equal}
    return {"all_match": len(mismatches) == 0, "mismatches": mismatches, "values": rows}


def find_struct_body(text: str, struct_name: str, tag: str | None = None) -> str:
    patterns = []
    if tag:
        patterns.append(r"typedef\s+struct\s+" + re.escape(tag) + r"\s*\{(.*?)\}\s*" + re.escape(struct_name) + r"\s*;")
    patterns.append(r"struct\s+_" + re.escape(struct_name) + r"\s*\{(.*?)\};")
    patterns.append(r"struct\s+" + re.escape(struct_name) + r"\s*\{(.*?)\};")
    for pat in patterns:
        m = re.search(pat, text, re.S)
        if m:
            return m.group(1)
    raise ValueError(f"struct {struct_name} not found")


def build_scalar_sizes(texts: list[str], enum_types: set[str]) -> dict[str, tuple[int, int]]:
    sizes: dict[str, tuple[int, int]] = {
        "int": (4, 4), "unsigned int": (4, 4), "unsigned short": (2, 2), "short": (2, 2),
        "long": (8, 8), "unsigned long": (8, 8), "size_t": (8, 8), "uInt": (4, 4), "uLong": (8, 8),
        "xmlChar": (1, 1), "char": (1, 1),
    }
    for e in enum_types:
        sizes[e] = (4, 4)
    joined = "\n".join(texts)
    for _ in range(10):
        changed = False
        for m in re.finditer(r"typedef\s+([A-Za-z_][A-Za-z0-9_\s]*)\s+([A-Za-z_][A-Za-z0-9_]*)\s*;", joined):
            src = " ".join(m.group(1).split()).replace("const ", "").strip()
            dst = m.group(2)
            if src in sizes and dst not in sizes:
                sizes[dst] = sizes[src]
                changed = True
        if not changed:
            break
    return sizes


def parse_fields(body: str, enum_types, scalar_sizes: dict[str, tuple[int, int]] | None = None) -> list[dict]:
    if scalar_sizes is None:
        scalar_sizes = build_scalar_sizes([], set(enum_types))
    body = re.sub(r"/\*.*?\*/", " ", body, flags=re.S)
    body = re.sub(r"//[^\n]*", "", body)
    body = body.replace("XML_DEPRECATED_MEMBER", " ")
    fields = []
    for seg in body.split(";"):
        seg = " ".join(seg.split()).strip()
        if not seg or seg.startswith("typedef") or "(" in seg:
            continue
        m = re.match(r"^(.*?)\s*([A-Za-z_][A-Za-z0-9_]*)$", seg)
        if not m:
            raise ValueError(f"cannot parse field segment: {seg!r}")
        left, fname = m.group(1).strip(), m.group(2)
        left = re.sub(r"\bFAR\b", " ", left)
        stars = left.count("*")
        btype = " ".join(left.replace("*", " ").split())
        btype = btype.replace("z_const", "").strip()
        btype = " ".join(btype.split())
        # trailing 'struct' pointer forms like 'struct _xmlNode *' handled above
        if stars:
            size, align = 8, 8
            kind = "pointer"
        elif btype in ("alloc_func", "free_func", "voidpf"):
            size, align = 8, 8
            kind = "pointer_typedef"
        elif scalar_sizes is not None and btype in scalar_sizes:
            size, align = scalar_sizes[btype]
            kind = "scalar"
        else:
            raise ValueError(f"unknown LP64 field type {btype!r} for {fname}")
        fields.append({"name": fname, "type": (btype + " " + "*" * stars).strip(),
                       "base_type": btype, "stars": stars, "size": size, "align": align,
                       "kind": kind})
    return fields


def compute_lp64_layout(fields: list[dict]) -> dict:
    off = 0
    max_align = 1
    for f in fields:
        a = f["align"]
        if off % a:
            off += a - (off % a)
        f["offset"] = off
        off += f["size"]
        if a > max_align:
            max_align = a
    if off % max_align:
        off += max_align - (off % max_align)
    return {"sizeof": off, "align": max_align, "fields": fields}


def parse_enum_body(text: str, typedef_name: str) -> dict[str, str]:
    text = re.sub(r"^\s*#.*$", "", text, flags=re.M)
    m = (re.search(r"enum\s+" + re.escape(typedef_name) + r"\s*\{([^{}]*)\}", text)
         or re.search(r"typedef\s+enum\s*\{([^{}]*)\}\s*" + re.escape(typedef_name), text))
    if not m:
        return {}
    out: dict[str, str] = {}
    cur = 0
    for part in m.group(1).split(","):
        part = part.strip()
        if not part:
            continue
        if "=" in part:
            k, v = part.split("=", 1)
            val = eval_int_expr(v.strip(), {})
            cur = val if val is not None else cur
            out[k.strip()] = str(cur)
        else:
            out[part] = str(cur)
        cur += 1
    return out


def extract_enum_typedefs(*texts: str) -> set[str]:
    names: set[str] = set()
    joined = "\n".join(texts)
    for m in re.finditer(r"typedef\s+enum(?:\s+[A-Za-z_][A-Za-z0-9_]*)?\s*\{.*?\}\s*([A-Za-z_][A-Za-z0-9_]*)", joined, re.S):
        names.add(m.group(1))
    return names


def compare_struct_struct(sdk_fields: list[dict], sdk_layout: dict, kv: dict, struct_name: str) -> dict:
    size_key = f"sizeof_{struct_name}"
    host_size = int(kv[size_key])
    mismatched_offsets = []
    field_rows = []
    host_field_names_from_keys = set()
    prefix = f"{struct_name}_off_"
    for k in kv:
        if k.startswith(prefix):
            host_field_names_from_keys.add(k[len(prefix):])
    sdk_names = [f["name"] for f in sdk_fields]
    for f in sdk_fields:
        k = f"{prefix}{f['name']}"
        h_off = int(kv[k]) if k in kv else None
        s_off = f["offset"]
        ok = (h_off == s_off)
        if not ok:
            mismatched_offsets.append(f["name"])
        field_rows.append({"field": f["name"], "sdk_offset": s_off, "host_offset": h_off, "match": ok, "sdk_type": f["type"]})
    extra_host_fields = sorted(host_field_names_from_keys - set(sdk_names))
    size_match = (sdk_layout["sizeof"] == host_size)
    return {
        "struct": struct_name,
        "sdk_lp64_sizeof": sdk_layout["sizeof"],
        "host_measured_sizeof": host_size,
        "size_match": size_match,
        "offsets_match": len(mismatched_offsets) == 0,
        "mismatched_fields": mismatched_offsets,
        "extra_host_probe_fields_not_in_sdk": extra_host_fields,
        "pointer_fields_access_compatible": len(mismatched_offsets) == 0,
        "fully_size_and_offset_identical": size_match and len(mismatched_offsets) == 0,
        "fields": field_rows,
    }


def run_analysis(xml_kv: dict, zlib_kv: dict) -> dict:
    sdk_zlib_text = strip_comments((SDK_INC / "zlib.h").read_text(encoding="utf-8", errors="replace"))
    host_zlib_text = strip_comments(HOST_ZLIB_H.read_text(encoding="utf-8", errors="replace"))
    sdk_zlib_defs = parse_defines(SDK_INC / "zlib.h")
    host_zlib_defs = parse_defines(HOST_ZLIB_H)
    if (SDK_INC / "zconf.h").is_file():
        sdk_zlib_defs = {**parse_defines(SDK_INC / "zconf.h"), **sdk_zlib_defs}
    if Path("/usr/include/zconf.h").is_file():
        host_zlib_defs = {**parse_defines(Path("/usr/include/zconf.h")), **host_zlib_defs}

    z_macros = [
        "Z_OK", "Z_STREAM_END", "Z_NEED_DICT", "Z_ERRNO", "Z_STREAM_ERROR",
        "Z_DATA_ERROR", "Z_MEM_ERROR", "Z_BUF_ERROR", "Z_VERSION_ERROR",
        "Z_NO_COMPRESSION", "Z_BEST_SPEED", "Z_BEST_COMPRESSION", "Z_DEFAULT_COMPRESSION",
        "Z_NO_FLUSH", "Z_PARTIAL_FLUSH", "Z_SYNC_FLUSH", "Z_FULL_FLUSH", "Z_FINISH",
        "Z_DEFLATED", "MAX_WBITS", "Z_BINARY", "Z_TEXT", "Z_UNKNOWN",
    ]
    zlib_macro_cmp = compare_macro_list(sdk_zlib_defs, host_zlib_defs, z_macros)
    zlib_ver = {
        "sdk_ZLIB_VERSION": sdk_zlib_defs.get("ZLIB_VERSION"),
        "host_ZLIB_VERSION": host_zlib_defs.get("ZLIB_VERSION"),
        "sdk_ZLIB_VERNUM": sdk_zlib_defs.get("ZLIB_VERNUM"),
        "host_ZLIB_VERNUM": host_zlib_defs.get("ZLIB_VERNUM"),
        "sdk_vernum_int": eval_int_expr(sdk_zlib_defs.get("ZLIB_VERNUM", "0"), sdk_zlib_defs),
        "host_vernum_int": eval_int_expr(host_zlib_defs.get("ZLIB_VERNUM", "0"), host_zlib_defs),
        "runtime_zlibVersion": zlib_kv.get("zlib_runtime_version"),
    }

    # z_stream_s layout in SDK
    sdk_zfields = parse_fields(find_struct_body(sdk_zlib_text, "z_stream", tag="z_stream_s"), set())
    sdk_zlayout = compute_lp64_layout(sdk_zfields)
    z_fields_kv = {
        "next_in": int(zlib_kv["offsetof_next_in"]),
        "avail_in": int(zlib_kv["offsetof_avail_in"]),
        "total_in": int(zlib_kv["offsetof_total_in"]),
        "next_out": int(zlib_kv["offsetof_next_out"]),
        "avail_out": int(zlib_kv["offsetof_avail_out"]),
        "total_out": int(zlib_kv["offsetof_total_out"]),
        "msg": int(zlib_kv["offsetof_msg"]),
        "state": int(zlib_kv["offsetof_state"]),
        "zalloc": int(zlib_kv["offsetof_zalloc"]),
        "zfree": int(zlib_kv["offsetof_zfree"]),
        "opaque": int(zlib_kv["offsetof_opaque"]),
        "data_type": int(zlib_kv["offsetof_data_type"]),
        "adler": int(zlib_kv["offsetof_adler"]),
        "reserved": int(zlib_kv["offsetof_reserved"]),
    }
    z_stream_rows = []
    z_mismatch = []
    for f in sdk_zlayout["fields"]:
        h_off = z_fields_kv.get(f["name"])
        ok = (h_off == f["offset"])
        if not ok:
            z_mismatch.append(f["name"])
        z_stream_rows.append({"field": f["name"], "sdk_offset": f["offset"], "host_offset": h_off, "match": ok})
    z_stream_cmp = {
        "sdk_lp64_sizeof": sdk_zlayout["sizeof"],
        "host_sizeof": int(zlib_kv["sizeof_z_stream"]),
        "size_match": sdk_zlayout["sizeof"] == int(zlib_kv["sizeof_z_stream"]),
        "mismatched_fields": z_mismatch,
        "fields": z_stream_rows,
    }

    # SQLite macros
    sdk_sql_defs = parse_defines(SDK_INC / "sqlite3.h")
    host_sql_defs = parse_defines(HOST_SQLITE_H)
    sql_names = [
        "SQLITE_OK", "SQLITE_ERROR", "SQLITE_INTERNAL", "SQLITE_PERM", "SQLITE_ABORT",
        "SQLITE_BUSY", "SQLITE_LOCKED", "SQLITE_NOMEM", "SQLITE_READONLY", "SQLITE_INTERRUPT",
        "SQLITE_IOERR", "SQLITE_CORRUPT", "SQLITE_NOTFOUND", "SQLITE_FULL", "SQLITE_CANTOPEN",
        "SQLITE_PROTOCOL", "SQLITE_EMPTY", "SQLITE_SCHEMA", "SQLITE_TOOBIG", "SQLITE_CONSTRAINT",
        "SQLITE_MISMATCH", "SQLITE_MISUSE", "SQLITE_NOLFS", "SQLITE_AUTH", "SQLITE_FORMAT",
        "SQLITE_RANGE", "SQLITE_NOTADB", "SQLITE_NOTICE", "SQLITE_WARNING", "SQLITE_ROW",
        "SQLITE_DONE", "SQLITE_OPEN_READONLY", "SQLITE_OPEN_READWRITE", "SQLITE_OPEN_CREATE",
        "SQLITE_OPEN_DELETEONCLOSE", "SQLITE_OPEN_EXCLUSIVE", "SQLITE_OPEN_AUTOPROXY",
        "SQLITE_OPEN_URI", "SQLITE_OPEN_MEMORY", "SQLITE_OPEN_MAIN_DB", "SQLITE_OPEN_FULLMUTEX",
        "SQLITE_OPEN_SHAREDCACHE", "SQLITE_OPEN_PRIVATECACHE",
        "SQLITE_CONFIG_SINGLETHREAD", "SQLITE_CONFIG_MULTITHREAD", "SQLITE_CONFIG_SERIALIZED",
        "SQLITE_CONSTRAINT_PRIMARYKEY",
    ]
    sqlite_macro_cmp = compare_macro_list(sdk_sql_defs, host_sql_defs, sql_names)

    # libxml2 structs
    sdk_tree_text = strip_comments((SDK_INC / "libxml2/libxml/tree.h").read_text(encoding="utf-8", errors="replace"))
    sdk_xmlerr_text = strip_comments((SDK_INC / "libxml2/libxml/xmlerror.h").read_text(encoding="utf-8", errors="replace"))
    sdk_parser_text = strip_comments((SDK_INC / "libxml2/libxml/parser.h").read_text(encoding="utf-8", errors="replace"))
    sdk_xmlver_text = strip_comments((SDK_INC / "libxml2/libxml/xmlversion.h").read_text(encoding="utf-8", errors="replace"))
    enum_types = extract_enum_typedefs(sdk_tree_text, sdk_xmlerr_text, sdk_parser_text, sdk_xmlver_text)
    sdk_scalar_sizes = build_scalar_sizes([sdk_tree_text, sdk_xmlerr_text, sdk_parser_text, sdk_xmlver_text], enum_types)

    xml_structs = {}
    for s in ["xmlNode", "xmlDoc", "xmlAttr", "xmlNs", "xmlError"]:
        body = find_struct_body(sdk_xmlerr_text if s == "xmlError" else sdk_tree_text, s)
        fields = parse_fields(body, enum_types, sdk_scalar_sizes)
        lay = compute_lp64_layout(fields)
        xml_structs[s] = compare_struct_struct(fields, lay, xml_kv, s)

    # Also compare SDK vs host field list/types directly (to note extra host fields and const changes)
    host_tree_text = strip_comments((HOST_XML_DIR / "libxml/tree.h").read_text(encoding="utf-8", errors="replace"))
    host_xmlerr_text = strip_comments((HOST_XML_DIR / "libxml/xmlerror.h").read_text(encoding="utf-8", errors="replace"))
    host_enum_types = extract_enum_typedefs(host_tree_text, host_xmlerr_text)
    host_scalar_sizes = build_scalar_sizes([host_tree_text, host_xmlerr_text], host_enum_types)
    xml_struct_notes = {}
    for s in ["xmlNode", "xmlDoc", "xmlAttr", "xmlNs", "xmlError"]:
        sb = parse_fields(find_struct_body(sdk_xmlerr_text if s == "xmlError" else sdk_tree_text, s), enum_types, sdk_scalar_sizes)
        hb = parse_fields(find_struct_body(host_xmlerr_text if s == "xmlError" else host_tree_text, s), host_enum_types, host_scalar_sizes)
        s_map = {f["name"]: f["type"] for f in sb}
        h_map = {f["name"]: f["type"] for f in hb}
        common = [n for n in s_map if n in h_map]
        xml_struct_notes[s] = {
            "sdk_only_fields": [n for n in s_map if n not in h_map],
            "host_only_fields": [n for n in h_map if n not in s_map],
            "order_of_common_fields_identical": common == [n for n in h_map if n in s_map],
            "type_text_changes": {n: {"sdk": s_map[n], "host": h_map[n]} for n in common if s_map[n] != h_map[n]},
        }

    libxml_ver_defs_sdk = parse_defines(SDK_INC / "libxml2/libxml/xmlversion.h")
    libxml_ver_defs_host = parse_defines(HOST_XML_DIR / "libxml/xmlversion.h")
    libxml_ver_defs_parser_sdk = parse_defines(SDK_INC / "libxml2/libxml/parser.h")
    libxml_ver_defs_parser_host = parse_defines(HOST_XML_DIR / "libxml/parser.h")
    xml_consts = {
        "LIBXML_VERSION_sdk": libxml_ver_defs_sdk.get("LIBXML_VERSION"),
        "LIBXML_VERSION_host": libxml_ver_defs_host.get("LIBXML_VERSION"),
        "XML_PARSE_FLAGS_ENUM": {
            k: {
                "sdk": int(parse_enum_body(sdk_parser_text, "xmlParserOption")[k], 0),
                "host_c_measured": int(xml_kv[k]),
                "host_header": int(parse_enum_body(strip_comments((HOST_XML_DIR / "libxml/parser.h").read_text(encoding="utf-8")), "xmlParserOption")[k], 0),
            }
            for k in ["XML_PARSE_NONET", "XML_PARSE_NOENT"]
        },
        "element_type_enums": {
            k: {
                "sdk": int(parse_enum_body(sdk_tree_text, "xmlElementType")[k], 0),
                "host_c_measured": int(xml_kv[k]),
                "host_header": int(parse_enum_body(host_tree_text, "xmlElementType")[k], 0),
            }
            for k in ["XML_ELEMENT_NODE", "XML_ATTRIBUTE_NODE", "XML_TEXT_NODE", "XML_DOCUMENT_NODE", "XML_NAMESPACE_DECL"]
        },
        "element_type_enums_all_match": None,
        "enum_sizeof_measured": int(xml_kv["sizeof_xmlElementType"]),
    }

    xml_consts["element_type_enums_all_match"] = all(
        v["sdk"] == v["host_c_measured"] == v["host_header"] for v in xml_consts["element_type_enums"].values()
    )
    xml_consts["parse_flags_all_match"] = all(
        v["sdk"] == v["host_c_measured"] == v["host_header"] for v in xml_consts["XML_PARSE_FLAGS_ENUM"].values()
    )
    return {
        "zlib": {"macros": zlib_macro_cmp, "version": zlib_ver, "z_stream_layout": z_stream_cmp},
        "sqlite3": {"macros": sqlite_macro_cmp},
        "libxml2": {"structs": xml_structs, "struct_notes": xml_struct_notes, "constants": xml_consts},
    }
