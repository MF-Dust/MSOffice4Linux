#!/usr/bin/env python3
"""Verify D13 host ABI offsets, constants, tbd/bindings parity and guest imports."""
import ctypes as C
import json
import re
import subprocess
import sys
from pathlib import Path


def parse_sdk_defines(path):
    out = {}
    for line in Path(path).read_text(errors="replace").splitlines():
        m = re.match(r"#\s*define\s+(\w+)\s+([^\n]+)", line)
        if not m:
            continue
        val = re.sub(r"/\*.*?\*/", "", m.group(2)).strip()
        if val and re.match(r"^[-+0-9a-fA-FxX()<|>&~\s]+$", val):
            try:
                out[m.group(1)] = eval(val, {}, {})
            except Exception:
                pass
    return out


def sdk_enum_value(sdk_root, enum_name, key):
    for p in sorted(Path(sdk_root).glob("*.h")):
        txt = p.read_text(errors="replace")
        m = re.search(r"typedef\s+enum\s*(?:\w+\s*)?\{([^}]*)\}\s*" + re.escape(enum_name) + r"\s*;", txt, re.S)
        if not m:
            m = re.search(r"enum\s+" + re.escape(enum_name) + r"\s*\{([^}]*)\}", txt, re.S)
        if not m:
            continue
        body = re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)
        val = 0
        for item in body.split(","):
            item = item.strip()
            if not item:
                continue
            if "=" in item:
                k, v = item.split("=", 1)
                val = eval(v.strip(), {}, {})
                k = k.strip()
            else:
                k = item
            if k == key:
                return val
            val += 1
    raise AssertionError(f"enum {enum_name}.{key} not found in SDK")


class z_stream(C.Structure):
    _fields_ = [
        ("next_in", C.c_void_p), ("avail_in", C.c_uint), ("total_in", C.c_ulong),
        ("next_out", C.c_void_p), ("avail_out", C.c_uint), ("total_out", C.c_ulong),
        ("msg", C.c_void_p), ("state", C.c_void_p), ("zalloc", C.c_void_p),
        ("zfree", C.c_void_p), ("opaque", C.c_void_p), ("data_type", C.c_int),
        ("adler", C.c_ulong), ("reserved", C.c_ulong),
    ]


class xmlNs(C.Structure):
    pass


class xmlNode(C.Structure):
    pass


class xmlAttr(C.Structure):
    pass


class xmlDoc(C.Structure):
    pass


xmlNsP, xmlNodeP, xmlAttrP, xmlDocP = C.POINTER(xmlNs), C.POINTER(xmlNode), C.POINTER(xmlAttr), C.POINTER(xmlDoc)

xmlNs._fields_ = [
    ("next", xmlNsP), ("type", C.c_int), ("href", C.c_void_p),
    ("prefix", C.c_void_p), ("_private", C.c_void_p), ("context", xmlDocP),
]
xmlNode._fields_ = [
    ("_private", C.c_void_p), ("type", C.c_int), ("name", C.c_void_p),
    ("children", xmlNodeP), ("last", xmlNodeP), ("parent", xmlNodeP), ("next", xmlNodeP),
    ("prev", xmlNodeP), ("doc", xmlDocP), ("ns", xmlNsP), ("content", C.c_void_p),
    ("properties", xmlAttrP), ("nsDef", xmlNsP), ("psvi", C.c_void_p),
    ("line", C.c_ushort), ("extra", C.c_ushort),
]
xmlAttr._fields_ = [
    ("_private", C.c_void_p), ("type", C.c_int), ("name", C.c_void_p),
    ("children", xmlNodeP), ("last", xmlNodeP), ("parent", xmlNodeP), ("next", xmlAttrP),
    ("prev", xmlAttrP), ("doc", xmlDocP), ("ns", xmlNsP), ("atype", C.c_int), ("psvi", C.c_void_p),
]
xmlDoc._fields_ = [
    ("_private", C.c_void_p), ("type", C.c_int), ("name", C.c_void_p),
    ("children", xmlNodeP), ("last", xmlNodeP), ("parent", xmlNodeP), ("next", xmlNodeP),
    ("prev", xmlNodeP), ("doc", xmlDocP), ("compression", C.c_int), ("standalone", C.c_int),
    ("intSubset", C.c_void_p), ("extSubset", C.c_void_p), ("oldNs", xmlNsP),
    ("version", C.c_void_p), ("encoding", C.c_void_p), ("ids", C.c_void_p),
    ("refs", C.c_void_p), ("URL", C.c_void_p), ("charset", C.c_int), ("dict", C.c_void_p),
    ("psvi", C.c_void_p), ("parseFlags", C.c_int), ("properties", C.c_int),
]


class xmlError(C.Structure):
    _fields_ = [
        ("domain", C.c_int), ("code", C.c_int), ("message", C.c_void_p), ("level", C.c_int),
        ("file", C.c_void_p), ("line", C.c_int), ("str1", C.c_void_p), ("str2", C.c_void_p),
        ("str3", C.c_void_p), ("int1", C.c_int), ("int2", C.c_int), ("ctxt", C.c_void_p), ("node", C.c_void_p),
    ]


sax_names = [
    "internalSubset", "isStandalone", "hasInternalSubset", "hasExternalSubset", "resolveEntity",
    "getEntity", "entityDecl", "notationDecl", "attributeDecl", "elementDecl", "unparsedEntityDecl",
    "setDocumentLocator", "startDocument", "endDocument", "startElement", "endElement", "reference",
    "characters", "ignorableWhitespace", "processingInstruction", "comment", "warning", "error",
    "fatalError", "getParameterEntity", "cdataBlock", "externalSubset", "initialized", "_private",
    "startElementNs", "endElementNs", "serror",
]
xmlSAXHandler = type("xmlSAXHandler", (C.Structure,), {
    "_fields_": [(n, C.c_uint if n == "initialized" else C.c_void_p) for n in sax_names],
})


class xmlXPathObject(C.Structure):
    _fields_ = [
        ("type", C.c_int), ("nodesetval", C.c_void_p), ("boolval", C.c_int),
        ("floatval", C.c_double), ("stringval", C.c_void_p), ("user", C.c_void_p),
        ("index", C.c_int), ("user2", C.c_void_p), ("index2", C.c_int),
    ]


class xmlNodeSet(C.Structure):
    _fields_ = [("nodeNr", C.c_int), ("nodeMax", C.c_int), ("nodeTab", C.c_void_p)]


def compute_sdk_consts(sdk_inc):
    """Compute expected constant values from macOS SDK headers (or load verified snapshot)."""
    expected = {}
    zsdk = parse_sdk_defines(sdk_inc / "zlib.h")
    zsdk.update(parse_sdk_defines(sdk_inc / "zconf.h"))
    for k in ["Z_OK", "Z_STREAM_END", "Z_NEED_DICT", "Z_ERRNO", "Z_STREAM_ERROR", "Z_DATA_ERROR",
              "Z_MEM_ERROR", "Z_BUF_ERROR", "Z_VERSION_ERROR", "Z_NO_FLUSH", "Z_PARTIAL_FLUSH",
              "Z_SYNC_FLUSH", "Z_FULL_FLUSH", "Z_FINISH", "Z_DEFAULT_COMPRESSION", "Z_DEFAULT_STRATEGY",
              "Z_DEFLATED", "MAX_WBITS"]:
        expected[k] = zsdk[k]
    ssdk = parse_sdk_defines(sdk_inc / "sqlite3.h")
    for k in ["SQLITE_OK", "SQLITE_ERROR", "SQLITE_BUSY", "SQLITE_NOMEM", "SQLITE_CONSTRAINT",
              "SQLITE_NOTFOUND", "SQLITE_MISUSE", "SQLITE_ROW", "SQLITE_DONE", "SQLITE_INTEGER",
              "SQLITE_FLOAT", "SQLITE_TEXT", "SQLITE_BLOB", "SQLITE_NULL", "SQLITE_OPEN_READONLY",
              "SQLITE_OPEN_READWRITE", "SQLITE_OPEN_CREATE", "SQLITE_OPEN_FULLMUTEX", "SQLITE_UTF8",
              "SQLITE_UTF16", "SQLITE_UTF16LE", "SQLITE_UTF16BE"]:
        expected[k] = ssdk[k]
    xsd_pi = parse_sdk_defines(sdk_inc / "libxml2/libxml/parserInternals.h")
    for k in ["XML_PARSE_NONET", "XML_PARSE_NOENT", "XML_PARSE_NOERROR", "XML_PARSE_NOWARNING",
              "XML_PARSE_DTDLOAD", "XML_PARSE_NODICT"]:
        expected[k] = sdk_enum_value(sdk_inc / "libxml2/libxml", "xmlParserOption", k)
    expected["XML_CHAR_ENCODING_UTF8"] = sdk_enum_value(sdk_inc / "libxml2/libxml", "xmlCharEncoding", "XML_CHAR_ENCODING_UTF8")
    for k in ["XML_ELEMENT_NODE", "XML_ATTRIBUTE_NODE", "XML_TEXT_NODE", "XML_ENTITY_REF_NODE", "XML_NAMESPACE_DECL", "XML_DOCUMENT_NODE"]:
        expected[k] = sdk_enum_value(sdk_inc / "libxml2/libxml", "xmlElementType", k)
    for k in ["XML_READER_TYPE_ELEMENT", "XML_READER_TYPE_TEXT", "XML_READER_TYPE_END_ELEMENT"]:
        expected[k] = sdk_enum_value(sdk_inc / "libxml2/libxml", "xmlReaderTypes", k)
    expected["XPATH_NODESET"] = sdk_enum_value(sdk_inc / "libxml2/libxml", "xmlXPathObjectType", "XPATH_NODESET")
    expected["XML_SUBSTITUTE_REF"] = xsd_pi["XML_SUBSTITUTE_REF"]
    return expected


def main():
    root = Path(sys.argv[1])
    probe_out = Path(sys.argv[2])
    runner_exports_file = Path(sys.argv[3])
    guest_bins = sys.argv[4:]
    sdk_inc = root / "upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/usr/include"

    sizes, offsets, consts = {}, {}, {}
    special = {}
    for line in probe_out.read_text().splitlines():
        parts = line.split()
        if not parts:
            continue
        tag = parts[0]
        if tag == "SIZE":
            sizes[parts[1]] = int(parts[2])
        elif tag == "OFF":
            offsets[(parts[1], parts[2])] = int(parts[3])
        elif tag == "CONST":
            consts[parts[1]] = int(parts[2])
        else:
            special[tag] = parts[1:]

    assert special["ABI_PROBE_DONE"] is not None, "host ABI probe incomplete"
    assert int(special["SQLITE_THREADSAFE"][0]) != 0, "host sqlite3 is not threadsafe"
    assert int(special["ZDEF_SDK_INIT"][0]) == 0, "host zlib rejected SDK ZLIB_VERSION"
    assert int(special["ZINFLATE_HOST_INIT"][0]) == 0, "host zlib rejected zlibVersion() in inflateInit2_"
    assert special["ZLIB"][1].startswith("1."), f"unexpected zlibVersion {special['ZLIB']}"

    models = {
        "z_stream": z_stream, "xmlNs": xmlNs, "xmlNode": xmlNode,
        "xmlDoc": xmlDoc, "xmlError": xmlError, "xmlSAXHandler": xmlSAXHandler,
        "xmlXPathObject": xmlXPathObject, "xmlNodeSet": xmlNodeSet,
    }
    checked_offsets = 0
    for sname, cls in models.items():
        assert C.sizeof(cls) == sizes[sname], f"{sname} size host={sizes[sname]} sdk_model={C.sizeof(cls)}"
        for fname, _ in cls._fields_:
            expected = getattr(cls, fname).offset
            actual = offsets.get((sname, fname))
            assert actual == expected, f"{sname}.{fname} host={actual} sdk_model={expected}"
            checked_offsets += 1
    # xmlAttr: all 12 common fields match; host adds trailing `id` pointer (SDK 96 -> host 104).
    for fname, _ in xmlAttr._fields_:
        expected = getattr(xmlAttr, fname).offset
        actual = offsets[("xmlAttr", fname)]
        assert actual == expected, f"xmlAttr.{fname} mismatch"
        checked_offsets += 1
    assert C.sizeof(xmlAttr) == 96 and sizes["xmlAttr"] - C.sizeof(xmlAttr) == 8, "xmlAttr trailing-size relation unexpected"
    assert checked_offsets == 129

    # Constants vs SDK headers (live SDK when present, else verified snapshot for clean checkouts).
    snapshot_path = root / "tests/compat/commonlib/sdk_constants_snapshot.json"
    sdk_live = sdk_inc.is_dir()
    if sdk_live:
        expected_sdk = compute_sdk_consts(sdk_inc)
        if snapshot_path.is_file():
            snap = json.loads(snapshot_path.read_text())
            assert expected_sdk == snap, "SDK constant snapshot drifted from live SDK headers"
    else:
        expected_sdk = {k: int(v) for k, v in json.loads(snapshot_path.read_text()).items()}
    sdk_source = "live" if sdk_live else "snapshot"
    for k, exp in expected_sdk.items():
        assert consts[k] == exp, f"constant {k}: host {consts[k]} vs sdk {exp}"

    # Parse bindings.txt.
    bindings = {}
    line_to_lib = {}
    for raw in (root / "tests/compat/commonlib/bindings.txt").read_text().splitlines():
        line = raw.strip()
        if not line or line.startswith("//"):
            continue
        m = re.match(r'^BIND\("([^"]+)",\s*"([^"]+)",\s*&guest_commonlibs::(\w+)\),$', line)
        assert m, f"unparseable bindings.txt line: {line}"
        lib, macho_sym, fn = m.groups()
        assert lib in ("/usr/lib/libz.1.dylib", "/usr/lib/libsqlite3.dylib", "/usr/lib/libxml2.2.dylib")
        assert macho_sym.startswith("_")
        bindings.setdefault(lib, {})[macho_sym] = fn
        line_to_lib[macho_sym] = lib
    assert sum(len(v) for v in bindings.values()) == sum(
        1 for l in (root / "tests/compat/commonlib/bindings.txt").read_text().splitlines() if l.strip().startswith("BIND(")
    ), "duplicate (library, symbol) bindings in bindings.txt"

    # Compare against runner --exports (proves private runner embedded exact lines).
    runner_exports = {}
    for line in runner_exports_file.read_text().splitlines():
        parts = line.split("\t")
        if len(parts) == 2 and parts[0] in bindings:
            runner_exports.setdefault(parts[0], {})[parts[1]] = True
    for lib, syms in bindings.items():
        assert set(runner_exports.get(lib, {})) == set(syms), f"runner exports mismatch for {lib}"

    # Compare .tbd symbol lists and guest undefined imports.
    tbd_map = {
        "/usr/lib/libz.1.dylib": "libz.tbd",
        "/usr/lib/libsqlite3.dylib": "libsqlite3.tbd",
        "/usr/lib/libxml2.2.dylib": "libxml2.tbd",
    }
    allowed_bare = set()
    sys_tbd = (root / "tests/compat/libSystem.tbd").read_text()
    sys_block = sys_tbd.split("symbols:", 1)[1].split("]", 1)[0]
    for tok in re.findall(r"[A-Za-z_][A-Za-z0-9_]*", sys_block):
        allowed_bare.add(tok.lstrip("_"))

    for lib, fname in tbd_map.items():
        txt = (root / "tests/compat/commonlib" / fname).read_text()
        assert f"install-name: '{lib}'" in txt
        syms_block = txt.split("symbols: [", 1)[1].split("]", 1)[0]
        tbd_syms = [s.strip() for s in syms_block.split(",") if s.strip()]
        assert len(tbd_syms) == len(set(tbd_syms)), f"duplicate symbols in {fname}"
        assert set(tbd_syms) == set(bindings[lib]), f"{fname} symbols != bindings.txt for {lib}"
        allowed_bare.update(s.lstrip("_") for s in tbd_syms)

    # Guest undefined symbols must resolve from our tbd files (or dynamic lookup if any).
    import_unverified = []
    for bpath in guest_bins:
        out = subprocess.check_output(["llvm-nm", "--undefined-only", bpath], text=True)
        for line in out.splitlines():
            tok = line.split()[-1] if line.split() else ""
            if not tok:
                continue
            if tok.lstrip("_") not in allowed_bare:
                import_unverified.append((bpath, tok))
    assert not import_unverified, f"guest undefined symbols not in tbd: {import_unverified[:10]}"

    # D5 static coverage summary (exact counts from read-only Word.json).
    d5_path = root / "logs/loader-d5-wsvGuvoU/Word.json"
    cov = {}
    if d5_path.is_file():
        d5 = json.loads(d5_path.read_text())
        for lib in sorted(bindings):
            d5_syms = {e["symbol"] for e in d5["system_imports"] if e["library"] == lib and not e["weak"]}
            cov[lib] = (len(d5_syms & set(bindings[lib])), len(d5_syms), sorted(d5_syms - set(bindings[lib])))

    print(f"ABI_OK offsets_checked={checked_offsets} sqlite_threadsafe=1 sdk_source={sdk_source} sdk_zlib_ver={special['ZLIB'][0]} host_zlib_ver={special['ZLIB'][1]}")
    src_dir = root / "tests/compat/commonlib"
    guest_src = "\n".join((src_dir / n).read_text() for n in ("guest_zlib.c", "guest_sqlite.c", "guest_xml.c"))
    if not cov:
        print("D5_COVERAGE_SKIPPED saved D5 metadata absent (optional local logs)")
    for lib, (hit, total, miss) in sorted(cov.items()):
        print(f"D5_COVERAGE {lib} {hit}/{total} missing={','.join(miss) if miss else '-'}")
        bound_syms = list(bindings[lib])
        uncalled = [s for s in bound_syms if not re.search(r"\b" + re.escape(s[1:]) + r"\s*\(", guest_src)]
        called = len(bound_syms) - len(uncalled)
        print(f"GUEST_CALLED {lib} called={called}/{len(bound_syms)} uncalled={','.join(sorted(uncalled)) if uncalled else '-'}")
    print(f"TBD_PARITY_OK bound_totals=" + ",".join(f"{lib}:{len(s)}" for lib, s in sorted(bindings.items())))


if __name__ == "__main__":
    main()
