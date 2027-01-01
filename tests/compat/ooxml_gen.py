#!/usr/bin/env python3
"""Deterministic, macro-free, offline OOXML fixtures (W0-W4, E0-E4, P0-P4).

Pure Python standard library only.  Generated packages use fixed ZIP metadata and
fixed relationship IDs so identical inputs produce byte-identical files.

CLI:
    python3 tests/compat/ooxml_gen.py OUT_DIR [--only W0,W1,...]

Python API:
    generate_all(out_dir, cases=None) -> dict[str, str]  (absolute file paths)
    build_docx(case, marker=None) -> bytes
    build_xlsx(case, a1_value=2, a2_value=3) -> bytes
    build_pptx(case, slide_order_mode="filename") -> bytes
    build_presentation(case="P1", slide_order_mode="filename") -> bytes
    generate_pptx_with_slide_order(path, case="P1", slide_order_mode="shuffled")

Positive keys are W0..W4, E0..E3, P0..P3.  Negative fixtures are returned under
explicit ``W4_*``, ``E4_*`` and ``P4_*`` keys and stored in ``OUT_DIR/negative``.
External hyperlinks (only in W3/W4) use TargetMode="External" with
https://example.invalid/ and are for display only; nothing fetches them.
"""

from __future__ import annotations

import argparse
import io
import json
import os
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET
import zipfile
import zlib

# Namespaces -----------------------------------------------------------------
W_NS = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
M_NS = "http://schemas.openxmlformats.org/officeDocument/2006/math"
S_NS = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
P_NS = "http://schemas.openxmlformats.org/presentationml/2006/main"
A_NS = "http://schemas.openxmlformats.org/drawingml/2006/main"
C_NS = "http://schemas.openxmlformats.org/drawingml/2006/chart"
XDR_NS = "http://schemas.openxmlformats.org/drawingml/2006/spreadsheetDrawing"
PIC_NS = "http://schemas.openxmlformats.org/drawingml/2006/picture"
WP_NS = "http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing"
R_NS = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
REL_NS = "http://schemas.openxmlformats.org/package/2006/relationships"
CT_NS = "http://schemas.openxmlformats.org/package/2006/content-types"
XML_NS = "http://www.w3.org/XML/1998/namespace"

RT_BASE = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
RT_OFFICE_DOCUMENT = RT_BASE + "/officeDocument"
RT_STYLES = RT_BASE + "/styles"
RT_HEADER = RT_BASE + "/header"
RT_FOOTER = RT_BASE + "/footer"
RT_IMAGE = RT_BASE + "/image"
RT_HYPERLINK = RT_BASE + "/hyperlink"
RT_WORKSHEET = RT_BASE + "/worksheet"
RT_SHARED_STRINGS = RT_BASE + "/sharedStrings"
RT_DRAWING = RT_BASE + "/drawing"
RT_CHART = RT_BASE + "/chart"
RT_SLIDE = RT_BASE + "/slide"
RT_SLIDE_MASTER = RT_BASE + "/slideMaster"
RT_SLIDE_LAYOUT = RT_BASE + "/slideLayout"
RT_THEME = RT_BASE + "/theme"
RT_NOTES_SLIDE = RT_BASE + "/notesSlide"
RT_NOTES_MASTER = RT_BASE + "/notesMaster"

CT_WORD = "application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"
CT_XLSX = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"
CT_PPTX = "application/vnd.openxmlformats-officedocument.presentationml.presentation.main+xml"
CT_W_STYLES = "application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml"
CT_W_HEADER = "application/vnd.openxmlformats-officedocument.wordprocessingml.header+xml"
CT_W_FOOTER = "application/vnd.openxmlformats-officedocument.wordprocessingml.footer+xml"
CT_X_SHEET = "application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"
CT_X_STYLES = "application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"
CT_X_SST = "application/vnd.openxmlformats-officedocument.spreadsheetml.sharedStrings+xml"
CT_DRAWING = "application/vnd.openxmlformats-officedocument.drawing+xml"
CT_CHART = "application/vnd.openxmlformats-officedocument.drawingml.chart+xml"
CT_SLIDE = "application/vnd.openxmlformats-officedocument.presentationml.slide+xml"
CT_SLIDE_MASTER = "application/vnd.openxmlformats-officedocument.presentationml.slideMaster+xml"
CT_SLIDE_LAYOUT = "application/vnd.openxmlformats-officedocument.presentationml.slideLayout+xml"
CT_THEME = "application/vnd.openxmlformats-officedocument.theme+xml"
CT_NOTES_SLIDE = "application/vnd.openxmlformats-officedocument.presentationml.notesSlide+xml"
CT_NOTES_MASTER = "application/vnd.openxmlformats-officedocument.presentationml.notesMaster+xml"

XML_DECL = b'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
ZIP_DATE = (2020, 1, 1, 0, 0, 0)
PNG_MEDIA = "media/image1.png"
P1_TITLES = ["第一页 标题 A", "Slide Two 标题 B", "第三页 中文 C"]
P1_BODIES = [
    ["第一段中文正文，Alpha。", "English paragraph with 中文混排。"],
    ["Second slide English body", "中文段落 Beta 标点，测试！"],
    ["第三页正文 Gamma 与数字 123", "PowerPoint 往返测试"],
]

for _prefix, _uri in (
    ("w", W_NS), ("m", M_NS), ("r", R_NS), ("wp", WP_NS), ("a", A_NS),
    ("pic", PIC_NS), ("p", P_NS), ("c", C_NS), ("xdr", XDR_NS), ("", S_NS),
):
    ET.register_namespace(_prefix, _uri)


def q(ns: str, tag: str) -> str:
    return f"{{{ns}}}{tag}"


def _xml_bytes(root: ET.Element, default_ns: str | None = None) -> bytes:
    # Only affects elements in default_ns; W/P/A/etc. keep their registered prefixes.
    ET.register_namespace("", default_ns or S_NS)
    body = ET.tostring(root, encoding="utf-8", xml_declaration=False)
    ET.register_namespace("", S_NS)
    return XML_DECL + body


def _content_types(overrides: dict[str, str]) -> bytes:
    root = ET.Element(q(CT_NS, "Types"))
    for ext, ctype in (
        ("rels", "application/vnd.openxmlformats-package.relationships+xml"),
        ("xml", "application/xml"),
        ("png", "image/png"),
    ):
        ET.SubElement(root, q(CT_NS, "Default"), {"Extension": ext, "ContentType": ctype})
    for part in sorted(overrides):
        ET.SubElement(
            root,
            q(CT_NS, "Override"),
            {"PartName": "/" + part.lstrip("/"), "ContentType": overrides[part]},
        )
    return _xml_bytes(root, CT_NS)


def _rels_xml(rels: list[tuple]) -> bytes:
    # Each tuple: (Id, Type, Target[, TargetMode])
    root = ET.Element(q(REL_NS, "Relationships"))
    for rel in rels:
        attrs = {"Id": rel[0], "Type": rel[1], "Target": rel[2]}
        if len(rel) > 3 and rel[3] is not None:
            attrs["TargetMode"] = rel[3]
        ET.SubElement(root, q(REL_NS, "Relationship"), attrs)
    return _xml_bytes(root, REL_NS)


def _zip_bytes(parts: dict[str, bytes], compress_type: int = zipfile.ZIP_DEFLATED) -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as zf:
        for name, data in parts.items():
            info = zipfile.ZipInfo(name, date_time=ZIP_DATE)
            info.compress_type = compress_type
            info.create_system = 0
            info.external_attr = 0
            zf.writestr(info, data)
    return buf.getvalue()


def make_png(width: int = 4, height: int = 3) -> bytes:
    """Build a valid 8-bit RGB PNG with zlib-compressed scanlines and CRCs."""

    def chunk(kind: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(kind + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0 (None)
        for x in range(width):
            raw.extend(((x * 60 + y * 15) % 256, (y * 80 + 30) % 256, (x * 40 + y * 50 + 100) % 256))
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), level=9))
        + chunk(b"IEND", b"")
    )


# Word helpers ---------------------------------------------------------------

def _w_text_run(text: str, bold: bool = False, italic: bool = False) -> ET.Element:
    r = ET.Element(q(W_NS, "r"))
    if bold or italic:
        rpr = ET.SubElement(r, q(W_NS, "rPr"))
        if bold:
            ET.SubElement(rpr, q(W_NS, "b"))
        if italic:
            ET.SubElement(rpr, q(W_NS, "i"))
    t = ET.SubElement(r, q(W_NS, "t"))
    if text[:1].isspace() or text[-1:].isspace():
        t.set(q(XML_NS, "space"), "preserve")
    t.text = text
    return r


def _w_p(text: str | None = None, style: str | None = None) -> ET.Element:
    p = ET.Element(q(W_NS, "p"))
    if style:
        ppr = ET.SubElement(p, q(W_NS, "pPr"))
        ET.SubElement(ppr, q(W_NS, "pStyle"), {q(W_NS, "val"): style})
    if text is not None:
        p.append(_w_text_run(text))
    return p


def _w_styles() -> bytes:
    root = ET.Element(q(W_NS, "styles"))
    dd = ET.SubElement(root, q(W_NS, "docDefaults"))
    rprd = ET.SubElement(dd, q(W_NS, "rPrDefault"))
    rpr = ET.SubElement(rprd, q(W_NS, "rPr"))
    ET.SubElement(rpr, q(W_NS, "sz"), {q(W_NS, "val"): "22"})
    pprd = ET.SubElement(dd, q(W_NS, "pPrDefault"))
    ET.SubElement(pprd, q(W_NS, "pPr"))

    normal = ET.SubElement(root, q(W_NS, "style"), {
        q(W_NS, "type"): "paragraph", q(W_NS, "default"): "1", q(W_NS, "styleId"): "Normal",
    })
    ET.SubElement(normal, q(W_NS, "name"), {q(W_NS, "val"): "Normal"})

    heading = ET.SubElement(root, q(W_NS, "style"), {
        q(W_NS, "type"): "paragraph", q(W_NS, "styleId"): "Heading1",
    })
    ET.SubElement(heading, q(W_NS, "name"), {q(W_NS, "val"): "heading 1"})
    ET.SubElement(heading, q(W_NS, "basedOn"), {q(W_NS, "val"): "Normal"})
    ET.SubElement(heading, q(W_NS, "next"), {q(W_NS, "val"): "Normal"})
    hppr = ET.SubElement(heading, q(W_NS, "pPr"))
    ET.SubElement(hppr, q(W_NS, "outlineLvl"), {q(W_NS, "val"): "0"})
    hrpr = ET.SubElement(heading, q(W_NS, "rPr"))
    ET.SubElement(hrpr, q(W_NS, "b"))
    ET.SubElement(hrpr, q(W_NS, "sz"), {q(W_NS, "val"): "32"})

    hyperlink = ET.SubElement(root, q(W_NS, "style"), {
        q(W_NS, "type"): "character", q(W_NS, "styleId"): "Hyperlink",
    })
    ET.SubElement(hyperlink, q(W_NS, "name"), {q(W_NS, "val"): "Hyperlink"})
    hr = ET.SubElement(hyperlink, q(W_NS, "rPr"))
    ET.SubElement(hr, q(W_NS, "color"), {q(W_NS, "val"): "0563C1"})
    ET.SubElement(hr, q(W_NS, "u"), {q(W_NS, "val"): "single"})
    return _xml_bytes(root)


def _w_table(rows: list[list[str]]) -> ET.Element:
    tbl = ET.Element(q(W_NS, "tbl"))
    tblpr = ET.SubElement(tbl, q(W_NS, "tblPr"))
    ET.SubElement(tblpr, q(W_NS, "tblW"), {q(W_NS, "w"): "0", q(W_NS, "type"): "auto"})
    grid = ET.SubElement(tbl, q(W_NS, "tblGrid"))
    for _ in rows[0]:
        ET.SubElement(grid, q(W_NS, "gridCol"), {q(W_NS, "w"): "2400"})
    for row in rows:
        tr = ET.SubElement(tbl, q(W_NS, "tr"))
        for cell in row:
            tc = ET.SubElement(tr, q(W_NS, "tc"))
            tcpr = ET.SubElement(tc, q(W_NS, "tcPr"))
            ET.SubElement(tcpr, q(W_NS, "tcW"), {q(W_NS, "w"): "2400", q(W_NS, "type"): "dxa"})
            tc.append(_w_p(cell))
    return tbl


def _w_sect_pr(with_hf: bool = False) -> ET.Element:
    sect = ET.Element(q(W_NS, "sectPr"))
    if with_hf:
        ET.SubElement(sect, q(W_NS, "headerReference"), {
            q(W_NS, "type"): "default", q(R_NS, "id"): "rId2",
        })
        ET.SubElement(sect, q(W_NS, "footerReference"), {
            q(W_NS, "type"): "default", q(R_NS, "id"): "rId3",
        })
    ET.SubElement(sect, q(W_NS, "pgSz"), {q(W_NS, "w"): "11906", q(W_NS, "h"): "16838"})
    ET.SubElement(sect, q(W_NS, "pgMar"), {
        q(W_NS, "top"): "1440", q(W_NS, "right"): "1440", q(W_NS, "bottom"): "1440",
        q(W_NS, "left"): "1440", q(W_NS, "header"): "851", q(W_NS, "footer"): "992",
        q(W_NS, "gutter"): "0",
    })
    return sect


def _w_drawing_p() -> ET.Element:
    p = _w_p()
    r = ET.SubElement(p, q(W_NS, "r"))
    drawing = ET.SubElement(r, q(W_NS, "drawing"))
    inline = ET.SubElement(drawing, q(WP_NS, "inline"), {
        "distT": "0", "distB": "0", "distL": "0", "distR": "0",
    })
    ET.SubElement(inline, q(WP_NS, "extent"), {"cx": "914400", "cy": "685800"})
    ET.SubElement(inline, q(WP_NS, "effectExtent"), {"l": "0", "t": "0", "r": "0", "b": "0"})
    ET.SubElement(inline, q(WP_NS, "docPr"), {"id": "1", "name": "Picture 1", "descr": "W3 PNG 4x3"})
    cnv = ET.SubElement(inline, q(WP_NS, "cNvGraphicFramePr"))
    ET.SubElement(cnv, q(A_NS, "graphicFrameLocks"), {"noChangeAspect": "1"})
    graphic = ET.SubElement(inline, q(A_NS, "graphic"))
    gdata = ET.SubElement(graphic, q(A_NS, "graphicData"), {
        "uri": "http://schemas.openxmlformats.org/drawingml/2006/picture",
    })
    pic = ET.SubElement(gdata, q(PIC_NS, "pic"))
    nv = ET.SubElement(pic, q(PIC_NS, "nvPicPr"))
    ET.SubElement(nv, q(PIC_NS, "cNvPr"), {"id": "0", "name": "image1.png"})
    ET.SubElement(nv, q(PIC_NS, "cNvPicPr"))
    bf = ET.SubElement(pic, q(PIC_NS, "blipFill"))
    ET.SubElement(bf, q(A_NS, "blip"), {q(R_NS, "embed"): "rId4"})
    stretch = ET.SubElement(bf, q(A_NS, "stretch"))
    ET.SubElement(stretch, q(A_NS, "fillRect"))
    sppr = ET.SubElement(pic, q(PIC_NS, "spPr"))
    xfrm = ET.SubElement(sppr, q(A_NS, "xfrm"))
    ET.SubElement(xfrm, q(A_NS, "off"), {"x": "0", "y": "0"})
    ET.SubElement(xfrm, q(A_NS, "ext"), {"cx": "914400", "cy": "685800"})
    geom = ET.SubElement(sppr, q(A_NS, "prstGeom"), {"prst": "rect"})
    ET.SubElement(geom, q(A_NS, "avLst"))
    return p


def _w_math_para() -> ET.Element:
    opara = ET.Element(q(M_NS, "oMathPara"))
    om = ET.SubElement(opara, q(M_NS, "oMath"))
    frac = ET.SubElement(om, q(M_NS, "f"))
    num = ET.SubElement(frac, q(M_NS, "num"))
    mr = ET.SubElement(num, q(M_NS, "r"))
    ET.SubElement(mr, q(M_NS, "t")).text = "1"
    den = ET.SubElement(frac, q(M_NS, "den"))
    mr = ET.SubElement(den, q(M_NS, "r"))
    ET.SubElement(mr, q(M_NS, "t")).text = "2"
    plus = ET.SubElement(om, q(M_NS, "r"))
    ET.SubElement(plus, q(M_NS, "t")).text = "+"
    ssup = ET.SubElement(om, q(M_NS, "sSup"))
    e = ET.SubElement(ssup, q(M_NS, "e"))
    mr = ET.SubElement(e, q(M_NS, "r"))
    ET.SubElement(mr, q(M_NS, "t")).text = "x"
    sup = ET.SubElement(ssup, q(M_NS, "sup"))
    mr = ET.SubElement(sup, q(M_NS, "r"))
    ET.SubElement(mr, q(M_NS, "t")).text = "2"
    # Wrap block OMML in a paragraph as Word does.
    p = ET.Element(q(W_NS, "p"))
    p.append(opara)
    return p


def build_docx(case: str, marker: str | None = None) -> bytes:
    case = case.upper()
    if case not in {"W0", "W1", "W2", "W3", "W4"}:
        raise ValueError(f"unsupported Word case: {case}")
    base = case
    doc = ET.Element(q(W_NS, "document"))
    body = ET.SubElement(doc, q(W_NS, "body"))
    with_hf = base in {"W3", "W4"}

    if base == "W0":
        body.append(_w_p())
    elif base == "W1":
        seed = marker if marker is not None else "UNIQUE-W1-中文"
        samples = [
            f"{seed}-0001 第一段：你好，Word！",
            f"{seed}-0002 中文标点测试，句号。分号；叹号！",
            f"{seed}-0003 引号“中文”与括号（测试）及书名号《标题》",
            f"{seed}-0004 English tail with 中文混排。",
        ]
        for idx, text in enumerate(samples):
            if idx == 2:
                p = _w_p()
                p.append(_w_text_run(text[:8]))
                p.append(_w_text_run(text[8:], bold=True))
                body.append(p)
            else:
                body.append(_w_p(text))
    elif base == "W2":
        body.append(_w_p("W2 标题 Heading1", style="Heading1"))
        p = _w_p()
        p.append(_w_text_run("加粗文本 Bold", bold=True))
        p.append(_w_text_run(" 与普通分隔 "))
        p.append(_w_text_run("斜体文本 Italic", italic=True))
        body.append(p)
        body.append(_w_table([["项目", "数量", "备注"], ["苹果", "12", "中文甲"], ["香蕉", "34", "中文乙"]]))
        bp = _w_p("分页前文本")
        br_run = ET.SubElement(bp, q(W_NS, "r"))
        ET.SubElement(br_run, q(W_NS, "br"), {q(W_NS, "type"): "page"})
        body.append(bp)
        body.append(_w_p("分页后文本"))
    else:  # W3 / W4
        body.append(_w_p("W3 图文混排与公式测试段落"))
        body.append(_w_drawing_p())
        hp = ET.SubElement(body, q(W_NS, "p"))
        hl = ET.SubElement(hp, q(W_NS, "hyperlink"), {q(R_NS, "id"): "rId5"})
        hr = ET.SubElement(hl, q(W_NS, "r"))
        hrpr = ET.SubElement(hr, q(W_NS, "rPr"))
        ET.SubElement(hrpr, q(W_NS, "rStyle"), {q(W_NS, "val"): "Hyperlink"})
        ET.SubElement(hr, q(W_NS, "t")).text = "示例外部超链接 example.invalid"
        body.append(_w_math_para())
        if base == "W4":
            body.append(_w_p("W4 长路径正例标记 LONG-PATH-OK-中文"))

    body.append(_w_sect_pr(with_hf=with_hf))
    parts: dict[str, bytes] = {}
    doc_rels = [("rId1", RT_STYLES, "styles.xml")]
    overrides_list = {
        "word/document.xml": CT_WORD,
        "word/styles.xml": CT_W_STYLES,
    }
    if with_hf:
        doc_rels.extend([
            ("rId2", RT_HEADER, "header1.xml"),
            ("rId3", RT_FOOTER, "footer1.xml"),
            ("rId4", RT_IMAGE, PNG_MEDIA),
            ("rId5", RT_HYPERLINK, "https://example.invalid/", "External"),
        ])
        overrides_list["word/header1.xml"] = CT_W_HEADER
        overrides_list["word/footer1.xml"] = CT_W_FOOTER
    parts["_rels/.rels"] = _rels_xml([("rId1", RT_OFFICE_DOCUMENT, "word/document.xml")])
    parts["word/_rels/document.xml.rels"] = _rels_xml(doc_rels)
    parts["word/document.xml"] = _xml_bytes(doc)
    parts["word/styles.xml"] = _w_styles()
    if with_hf:
        hdr = ET.Element(q(W_NS, "hdr"))
        hdr.append(_w_p("页眉：自建文档 W3 Header 固定文本"))
        ftr = ET.Element(q(W_NS, "ftr"))
        ftr.append(_w_p("页脚：W3 Footer 2020 固定文本"))
        parts["word/header1.xml"] = _xml_bytes(hdr)
        parts["word/footer1.xml"] = _xml_bytes(ftr)
        parts["word/media/image1.png"] = make_png(4, 3)
    ordered = {"[Content_Types].xml": _content_types(overrides_list)}
    ordered.update(parts)
    return _zip_bytes(ordered)


# Excel helpers --------------------------------------------------------------

def _col_index(letters: str) -> int:
    n = 0
    for ch in letters:
        n = n * 26 + (ord(ch) - ord("A") + 1)
    return n


def _cell_sort_key(ref: str) -> tuple[int, int]:
    letters = "".join(c for c in ref if c.isalpha())
    digits = "".join(c for c in ref if c.isdigit())
    return int(digits), _col_index(letters)


def _make_cell(ref: str, value=None, t: str | None = None, s: int | None = None,
               formula: str | None = None) -> tuple[str, ET.Element]:
    attrs = {"r": ref}
    if t:
        attrs["t"] = t
    if s is not None:
        attrs["s"] = str(s)
    c = ET.Element(q(S_NS, "c"), attrs)
    if t == "inlineStr":
        is_el = ET.SubElement(c, q(S_NS, "is"))
        ET.SubElement(is_el, q(S_NS, "t")).text = "" if value is None else str(value)
    else:
        if formula is not None:
            ET.SubElement(c, q(S_NS, "f")).text = formula
        if value is not None:
            ET.SubElement(c, q(S_NS, "v")).text = str(value)
    return ref, c


def _col_letter(n: int) -> str:
    out = ""
    while n > 0:
        n, rem = divmod(n - 1, 26)
        out = chr(ord("A") + rem) + out
    return out


def _sheet_xml(cells: list[tuple[str, ET.Element]], merges: list[str] | None = None,
               autofilter: str | None = None, freeze: bool = False,
               drawing_rid: str | None = None) -> bytes:
    root = ET.Element(q(S_NS, "worksheet"))
    if cells:
        row_nums = [_cell_sort_key(ref)[0] for ref, _ in cells]
        col_nums = [_cell_sort_key(ref)[1] for ref, _ in cells]
        min_ref = f"{_col_letter(min(col_nums))}{min(row_nums)}"
        max_ref = f"{_col_letter(max(col_nums))}{max(row_nums)}"
        dim_ref = min_ref if min_ref == max_ref else f"{min_ref}:{max_ref}"
    else:
        dim_ref = "A1"
    ET.SubElement(root, q(S_NS, "dimension"), {"ref": dim_ref})
    views = ET.SubElement(root, q(S_NS, "sheetViews"))
    view = ET.SubElement(views, q(S_NS, "sheetView"), {"workbookViewId": "0"})
    if freeze:
        ET.SubElement(view, q(S_NS, "pane"), {
            "xSplit": "1", "ySplit": "1", "topLeftCell": "B2",
            "activePane": "bottomRight", "state": "frozen",
        })
    ET.SubElement(root, q(S_NS, "sheetFormatPr"), {"defaultRowHeight": "15"})
    data = ET.SubElement(root, q(S_NS, "sheetData"))
    by_row: dict[int, list[tuple[str, ET.Element]]] = {}
    for ref, c in sorted(cells, key=lambda item: _cell_sort_key(item[0])):
        row_no = _cell_sort_key(ref)[0]
        by_row.setdefault(row_no, []).append((ref, c))
    for row_no in sorted(by_row):
        row = ET.SubElement(data, q(S_NS, "row"), {"r": str(row_no)})
        for _ref, c in by_row[row_no]:
            row.append(c)
    if autofilter:
        ET.SubElement(root, q(S_NS, "autoFilter"), {"ref": autofilter})
    if merges:
        mc = ET.SubElement(root, q(S_NS, "mergeCells"), {"count": str(len(merges))})
        for ref in merges:
            ET.SubElement(mc, q(S_NS, "mergeCell"), {"ref": ref})
    ET.SubElement(root, q(S_NS, "pageMargins"), {
        "left": "0.7", "right": "0.7", "top": "0.75", "bottom": "0.75",
        "header": "0.3", "footer": "0.3",
    })
    if drawing_rid:
        ET.SubElement(root, q(S_NS, "drawing"), {q(R_NS, "id"): drawing_rid})
    return _xml_bytes(root, S_NS)


def _styles_xml() -> bytes:
    root = ET.Element(q(S_NS, "styleSheet"))
    nfs = ET.SubElement(root, q(S_NS, "numFmts"), {"count": "1"})
    ET.SubElement(nfs, q(S_NS, "numFmt"), {"numFmtId": "164", "formatCode": "¥#,##0.00"})
    fonts = ET.SubElement(root, q(S_NS, "fonts"), {"count": "1"})
    font = ET.SubElement(fonts, q(S_NS, "font"))
    ET.SubElement(font, q(S_NS, "sz"), {"val": "11"})
    ET.SubElement(font, q(S_NS, "name"), {"val": "Calibri"})
    fills = ET.SubElement(root, q(S_NS, "fills"), {"count": "2"})
    for pat in ("none", "gray125"):
        f = ET.SubElement(fills, q(S_NS, "fill"))
        ET.SubElement(f, q(S_NS, "patternFill"), {"patternType": pat})
    borders = ET.SubElement(root, q(S_NS, "borders"), {"count": "1"})
    b = ET.SubElement(borders, q(S_NS, "border"))
    for side in ("left", "right", "top", "bottom", "diagonal"):
        ET.SubElement(b, q(S_NS, side))
    csx = ET.SubElement(root, q(S_NS, "cellStyleXfs"), {"count": "1"})
    ET.SubElement(csx, q(S_NS, "xf"), {
        "numFmtId": "0", "fontId": "0", "fillId": "0", "borderId": "0",
    })
    cxs = ET.SubElement(root, q(S_NS, "cellXfs"), {"count": "3"})
    ET.SubElement(cxs, q(S_NS, "xf"), {
        "numFmtId": "0", "fontId": "0", "fillId": "0", "borderId": "0", "xfId": "0",
    })
    ET.SubElement(cxs, q(S_NS, "xf"), {
        "numFmtId": "14", "fontId": "0", "fillId": "0", "borderId": "0", "xfId": "0",
        "applyNumberFormat": "1",
    })
    ET.SubElement(cxs, q(S_NS, "xf"), {
        "numFmtId": "164", "fontId": "0", "fillId": "0", "borderId": "0", "xfId": "0",
        "applyNumberFormat": "1",
    })
    styles = ET.SubElement(root, q(S_NS, "cellStyles"), {"count": "1"})
    ET.SubElement(styles, q(S_NS, "cellStyle"), {"name": "Normal", "xfId": "0", "builtinId": "0"})
    return _xml_bytes(root, S_NS)


def _sst_xml(strings: list[str]) -> bytes:
    root = ET.Element(q(S_NS, "sst"), {"count": str(len(strings)), "uniqueCount": str(len(strings))})
    for s in strings:
        si = ET.SubElement(root, q(S_NS, "si"))
        t = ET.SubElement(si, q(S_NS, "t"))
        if s[:1].isspace() or s[-1:].isspace():
            t.set(q(XML_NS, "space"), "preserve")
        t.text = s
    return _xml_bytes(root, S_NS)


def _drawing_xml() -> bytes:
    root = ET.Element(q(XDR_NS, "wsDr"))
    # Picture anchor
    a1 = ET.SubElement(root, q(XDR_NS, "oneCellAnchor"))
    fr = ET.SubElement(a1, q(XDR_NS, "from"))
    for tag, val in (("col", "4"), ("colOff", "0"), ("row", "1"), ("rowOff", "0")):
        ET.SubElement(fr, q(XDR_NS, tag)).text = val
    ET.SubElement(a1, q(XDR_NS, "ext"), {"cx": "914400", "cy": "685800"})
    pic = ET.SubElement(a1, q(XDR_NS, "pic"))
    nv = ET.SubElement(pic, q(XDR_NS, "nvPicPr"))
    ET.SubElement(nv, q(XDR_NS, "cNvPr"), {"id": "2", "name": "嵌入图片 1"})
    cnv = ET.SubElement(nv, q(XDR_NS, "cNvPicPr"))
    ET.SubElement(cnv, q(A_NS, "picLocks"), {"noChangeAspect": "1"})
    bf = ET.SubElement(pic, q(XDR_NS, "blipFill"))
    ET.SubElement(bf, q(A_NS, "blip"), {q(R_NS, "embed"): "rId1"})
    st = ET.SubElement(bf, q(A_NS, "stretch"))
    ET.SubElement(st, q(A_NS, "fillRect"))
    sppr = ET.SubElement(pic, q(XDR_NS, "spPr"))
    geom = ET.SubElement(sppr, q(A_NS, "prstGeom"), {"prst": "rect"})
    ET.SubElement(geom, q(A_NS, "avLst"))
    ET.SubElement(a1, q(XDR_NS, "clientData"))

    # Chart anchor
    a2 = ET.SubElement(root, q(XDR_NS, "oneCellAnchor"))
    fr2 = ET.SubElement(a2, q(XDR_NS, "from"))
    for tag, val in (("col", "0"), ("colOff", "0"), ("row", "8"), ("rowOff", "0")):
        ET.SubElement(fr2, q(XDR_NS, tag)).text = val
    ET.SubElement(a2, q(XDR_NS, "ext"), {"cx": "5486400", "cy": "3200400"})
    gf = ET.SubElement(a2, q(XDR_NS, "graphicFrame"), {"macro": ""})
    nvgf = ET.SubElement(gf, q(XDR_NS, "nvGraphicFramePr"))
    ET.SubElement(nvgf, q(XDR_NS, "cNvPr"), {"id": "3", "name": "销售图表 1"})
    ET.SubElement(nvgf, q(XDR_NS, "cNvGraphicFramePr"))
    xfrm = ET.SubElement(gf, q(XDR_NS, "xfrm"))
    ET.SubElement(xfrm, q(A_NS, "off"), {"x": "0", "y": "0"})
    ET.SubElement(xfrm, q(A_NS, "ext"), {"cx": "5486400", "cy": "3200400"})
    graphic = ET.SubElement(gf, q(A_NS, "graphic"))
    gd = ET.SubElement(graphic, q(A_NS, "graphicData"), {
        "uri": "http://schemas.openxmlformats.org/drawingml/2006/chart",
    })
    ET.SubElement(gd, q(C_NS, "chart"), {q(R_NS, "id"): "rId2"})
    ET.SubElement(a2, q(XDR_NS, "clientData"))
    return _xml_bytes(root, S_NS)


def _chart_xml() -> bytes:
    root = ET.Element(q(C_NS, "chartSpace"))
    ET.SubElement(root, q(C_NS, "lang"), {"val": "zh-CN"})
    chart = ET.SubElement(root, q(C_NS, "chart"))
    title = ET.SubElement(chart, q(C_NS, "title"))
    tx = ET.SubElement(title, q(C_NS, "tx"))
    rich = ET.SubElement(tx, q(C_NS, "rich"))
    ET.SubElement(rich, q(A_NS, "bodyPr"))
    ET.SubElement(rich, q(A_NS, "lstStyle"))
    ap = ET.SubElement(rich, q(A_NS, "p"))
    ar = ET.SubElement(ap, q(A_NS, "r"))
    ET.SubElement(ar, q(A_NS, "t")).text = "季度销售图表"
    ET.SubElement(title, q(C_NS, "overlay"), {"val": "0"})
    plot = ET.SubElement(chart, q(C_NS, "plotArea"))
    ET.SubElement(plot, q(C_NS, "layout"))
    bar = ET.SubElement(plot, q(C_NS, "barChart"))
    ET.SubElement(bar, q(C_NS, "barDir"), {"val": "col"})
    ET.SubElement(bar, q(C_NS, "grouping"), {"val": "clustered"})
    ET.SubElement(bar, q(C_NS, "varyColors"), {"val": "0"})
    ser = ET.SubElement(bar, q(C_NS, "ser"))
    ET.SubElement(ser, q(C_NS, "idx"), {"val": "0"})
    ET.SubElement(ser, q(C_NS, "order"), {"val": "0"})
    stx = ET.SubElement(ser, q(C_NS, "tx"))
    sref = ET.SubElement(stx, q(C_NS, "strRef"))
    ET.SubElement(sref, q(C_NS, "f")).text = "Data!$B$1"
    scache = ET.SubElement(sref, q(C_NS, "strCache"))
    ET.SubElement(scache, q(C_NS, "ptCount"), {"val": "1"})
    pt = ET.SubElement(scache, q(C_NS, "pt"), {"idx": "0"})
    ET.SubElement(pt, q(C_NS, "v")).text = "销量"
    cat = ET.SubElement(ser, q(C_NS, "cat"))
    cref = ET.SubElement(cat, q(C_NS, "strRef"))
    ET.SubElement(cref, q(C_NS, "f")).text = "Data!$A$2:$A$4"
    ccache = ET.SubElement(cref, q(C_NS, "strCache"))
    ET.SubElement(ccache, q(C_NS, "ptCount"), {"val": "3"})
    for i, label in enumerate(("一月", "二月", "三月")):
        p = ET.SubElement(ccache, q(C_NS, "pt"), {"idx": str(i)})
        ET.SubElement(p, q(C_NS, "v")).text = label
    val = ET.SubElement(ser, q(C_NS, "val"))
    vref = ET.SubElement(val, q(C_NS, "numRef"))
    ET.SubElement(vref, q(C_NS, "f")).text = "Data!$B$2:$B$4"
    vcache = ET.SubElement(vref, q(C_NS, "numCache"))
    ET.SubElement(vcache, q(C_NS, "formatCode")).text = "General"
    ET.SubElement(vcache, q(C_NS, "ptCount"), {"val": "3"})
    for i, v in enumerate((10, 20, 30)):
        p = ET.SubElement(vcache, q(C_NS, "pt"), {"idx": str(i)})
        ET.SubElement(p, q(C_NS, "v")).text = str(v)
    ET.SubElement(bar, q(C_NS, "axId"), {"val": "111111111"})
    ET.SubElement(bar, q(C_NS, "axId"), {"val": "222222222"})
    for tag, aid, pos, cross in (
        ("catAx", "111111111", "b", "222222222"),
        ("valAx", "222222222", "l", "111111111"),
    ):
        ax = ET.SubElement(plot, q(C_NS, tag))
        ET.SubElement(ax, q(C_NS, "axId"), {"val": aid})
        scaling = ET.SubElement(ax, q(C_NS, "scaling"))
        ET.SubElement(scaling, q(C_NS, "orientation"), {"val": "minMax"})
        ET.SubElement(ax, q(C_NS, "delete"), {"val": "0"})
        ET.SubElement(ax, q(C_NS, "axPos"), {"val": pos})
        ET.SubElement(ax, q(C_NS, "crossAx"), {"val": cross})
    legend = ET.SubElement(chart, q(C_NS, "legend"))
    ET.SubElement(legend, q(C_NS, "legendPos"), {"val": "r"})
    ET.SubElement(legend, q(C_NS, "overlay"), {"val": "0"})
    ET.SubElement(chart, q(C_NS, "plotVisOnly"), {"val": "1"})
    ET.SubElement(chart, q(C_NS, "dispBlanksAs"), {"val": "gap"})
    return _xml_bytes(root)


def build_xlsx(case: str, a1_value=2, a2_value=3) -> bytes:
    """Build an XLSX fixture.

    For E2, sheet ``数据`` has A1=a1_value, A2=a2_value, B1=SUM(A1:A2) with cached
    a1+a2, and sheet ``汇总`` has A1 formula ``数据!B1`` with the same cache.
    Pass a2_value=7 to generate the post-edit 9-value variant.
    """
    case = case.upper()
    if case not in {"E0", "E1", "E2", "E3"}:
        raise ValueError(f"unsupported Excel case: {case}")

    parts: dict[str, bytes] = {}
    sheet_defs: list[tuple[str, bytes, list[tuple]]] = []  # (name, xml_bytes, sheet_rels)
    sst: list[str] | None = None
    extra_parts: dict[str, bytes] = {}

    if case == "E0":
        sheet_defs.append(("Sheet1", _sheet_xml([]), []))
    elif case == "E1":
        sst = ["中文文本", "含中文标点，测试！"]
        cells = [
            _make_cell("A1", 42),
            _make_cell("A2", "3.1415"),
            _make_cell("B1", 0, t="s"),
            _make_cell("B2", 1, t="s"),
            _make_cell("C1", 45292, s=1),          # 1900-date system -> 2024-01-01
            _make_cell("C2", "1234.5", s=2),       # custom ¥#,##0.00
            _make_cell("D1", None),                # explicit blank cell
            _make_cell("E1", "内联字符串", t="inlineStr"),
        ]
        sheet_defs.append(("数据", _sheet_xml(cells), []))
    elif case == "E2":
        sst = ["输入数据", "跨表引用结果"]
        total = float(a1_value) + float(a2_value)
        total_str = str(int(total)) if total.is_integer() else str(total)
        a1_s = str(int(a1_value)) if float(a1_value).is_integer() else str(a1_value)
        a2_s = str(int(a2_value)) if float(a2_value).is_integer() else str(a2_value)
        s1_cells = [
            _make_cell("A1", a1_s),
            _make_cell("A2", a2_s),
            _make_cell("B1", total_str, formula="SUM(A1:A2)"),
            _make_cell("C1", 0, t="s"),
        ]
        s2_cells = [
            _make_cell("A1", total_str, formula="数据!B1"),
            _make_cell("C1", 1, t="s"),
        ]
        sheet_defs.append(("数据", _sheet_xml(s1_cells), []))
        sheet_defs.append(("汇总", _sheet_xml(s2_cells), []))
    else:  # E3
        sst = ["季度销售汇总", "销量"]
        main_cells = [
            _make_cell("A1", 0, t="s"),
            _make_cell("A3", "月份", t="inlineStr"),
            _make_cell("B3", "地区", t="inlineStr"),
            _make_cell("C3", "值", t="inlineStr"),
        ]
        for idx, label in enumerate(("一月", "二月", "三月")):
            row = 4 + idx
            main_cells.append(_make_cell(f"A{row}", label, t="inlineStr"))
            main_cells.append(_make_cell(f"B{row}", "华东", t="inlineStr"))
        data_cells = [
            _make_cell("A1", "项目", t="inlineStr"),
            _make_cell("B1", 1, t="s"),
            _make_cell("A2", "一月", t="inlineStr"), _make_cell("B2", 10),
            _make_cell("A3", "二月", t="inlineStr"), _make_cell("B3", 20),
            _make_cell("A4", "三月", t="inlineStr"), _make_cell("B4", 30),
        ]
        s1_rels = [("rIdDrawing1", RT_DRAWING, "../drawings/drawing1.xml")]
        sheet_defs.append((
            "汇总",
            _sheet_xml(main_cells, merges=["A1:C1"], autofilter="A3:C6", freeze=True,
                       drawing_rid="rIdDrawing1"),
            s1_rels,
        ))
        sheet_defs.append(("Data", _sheet_xml(data_cells), []))
        extra_parts["xl/drawings/drawing1.xml"] = _drawing_xml()
        extra_parts["xl/drawings/_rels/drawing1.xml.rels"] = _rels_xml([
            ("rId1", RT_IMAGE, "../media/image1.png"),
            ("rId2", RT_CHART, "../charts/chart1.xml"),
        ])
        extra_parts["xl/media/image1.png"] = make_png(4, 3)
        extra_parts["xl/charts/chart1.xml"] = _chart_xml()

    n = len(sheet_defs)
    wb = ET.Element(q(S_NS, "workbook"))
    ET.SubElement(wb, q(S_NS, "workbookPr"), {"date1904": "0"})
    sheets_el = ET.SubElement(wb, q(S_NS, "sheets"))
    wb_rels = []
    overrides = {"xl/workbook.xml": CT_XLSX, "xl/styles.xml": CT_X_STYLES}
    for i, (name, xml_bytes, s_rels) in enumerate(sheet_defs, start=1):
        rid = f"rId{i}"
        ET.SubElement(sheets_el, q(S_NS, "sheet"), {
            "name": name, "sheetId": str(i), q(R_NS, "id"): rid,
        })
        wb_rels.append((rid, RT_WORKSHEET, f"worksheets/sheet{i}.xml"))
        overrides[f"xl/worksheets/sheet{i}.xml"] = CT_X_SHEET
        parts[f"xl/worksheets/sheet{i}.xml"] = xml_bytes
        if s_rels:
            parts[f"xl/worksheets/_rels/sheet{i}.xml.rels"] = _rels_xml(s_rels)
    ET.SubElement(wb, q(S_NS, "calcPr"), {"calcId": "171027", "fullCalcOnLoad": "1"})
    wb_rels.append((f"rId{n + 1}", RT_STYLES, "styles.xml"))
    if sst is not None:
        wb_rels.append((f"rId{n + 2}", RT_SHARED_STRINGS, "sharedStrings.xml"))
        parts["xl/sharedStrings.xml"] = _sst_xml(sst)
        overrides["xl/sharedStrings.xml"] = CT_X_SST

    tail: dict[str, bytes] = {}
    tail["_rels/.rels"] = _rels_xml([("rId1", RT_OFFICE_DOCUMENT, "xl/workbook.xml")])
    tail["xl/workbook.xml"] = _xml_bytes(wb, S_NS)
    tail["xl/_rels/workbook.xml.rels"] = _rels_xml(wb_rels)
    tail["xl/styles.xml"] = _styles_xml()
    for k, v in parts.items():
        tail[k] = v
    for k, v in extra_parts.items():
        tail[k] = v
    ordered = {"[Content_Types].xml": _content_types(overrides)}
    ordered.update(tail)
    return _zip_bytes(ordered)


# PowerPoint helpers ---------------------------------------------------------

def _a_xfrm(parent: ET.Element, x: int, y: int, cx: int, cy: int, tag: str = "xfrm") -> ET.Element:
    xfrm = ET.SubElement(parent, q(A_NS, tag))
    ET.SubElement(xfrm, q(A_NS, "off"), {"x": str(x), "y": str(y)})
    ET.SubElement(xfrm, q(A_NS, "ext"), {"cx": str(cx), "cy": str(cy)})
    return xfrm


def _sp_tree() -> ET.Element:
    tree = ET.Element(q(P_NS, "spTree"))
    nv = ET.SubElement(tree, q(P_NS, "nvGrpSpPr"))
    ET.SubElement(nv, q(P_NS, "cNvPr"), {"id": "1", "name": ""})
    ET.SubElement(nv, q(P_NS, "cNvGrpSpPr"))
    ET.SubElement(nv, q(P_NS, "nvPr"))
    gpr = ET.SubElement(tree, q(P_NS, "grpSpPr"))
    xfrm = ET.SubElement(gpr, q(A_NS, "xfrm"))
    ET.SubElement(xfrm, q(A_NS, "off"), {"x": "0", "y": "0"})
    ET.SubElement(xfrm, q(A_NS, "ext"), {"cx": "0", "cy": "0"})
    ET.SubElement(xfrm, q(A_NS, "chOff"), {"x": "0", "y": "0"})
    ET.SubElement(xfrm, q(A_NS, "chExt"), {"cx": "0", "cy": "0"})
    return tree


def _a_txbody(parent: ET.Element, paragraphs: list[str]) -> ET.Element:
    body = ET.SubElement(parent, q(P_NS, "txBody"))
    ET.SubElement(body, q(A_NS, "bodyPr"), {"wrap": "square"})
    ET.SubElement(body, q(A_NS, "lstStyle"))
    for text in paragraphs:
        p = ET.SubElement(body, q(A_NS, "p"))
        r = ET.SubElement(p, q(A_NS, "r"))
        ET.SubElement(r, q(A_NS, "rPr"), {"lang": "zh-CN", "dirty": "0"})
        ET.SubElement(r, q(A_NS, "t")).text = text
        ET.SubElement(p, q(A_NS, "endParaRPr"), {"lang": "zh-CN", "dirty": "0"})
    return body


def _p_shape(tree: ET.Element, sid: int, name: str, x: int, y: int, cx: int, cy: int,
             paragraphs: list[str], ph: str | None = None, idx: str | None = None,
             geom: str = "rect") -> ET.Element:
    sp = ET.SubElement(tree, q(P_NS, "sp"))
    nv = ET.SubElement(sp, q(P_NS, "nvSpPr"))
    ET.SubElement(nv, q(P_NS, "cNvPr"), {"id": str(sid), "name": name})
    cnv_attrs = {"txBox": "1"} if ph is None else {}
    ET.SubElement(nv, q(P_NS, "cNvSpPr"), cnv_attrs)
    nvp = ET.SubElement(nv, q(P_NS, "nvPr"))
    if ph:
        attrs = {"type": ph}
        if idx is not None:
            attrs["idx"] = idx
        ET.SubElement(nvp, q(P_NS, "ph"), attrs)
    sppr = ET.SubElement(sp, q(P_NS, "spPr"))
    _a_xfrm(sppr, x, y, cx, cy)
    g = ET.SubElement(sppr, q(A_NS, "prstGeom"), {"prst": geom})
    ET.SubElement(g, q(A_NS, "avLst"))
    _a_txbody(sp, paragraphs)
    return sp


def _theme_xml() -> bytes:
    root = ET.Element(q(A_NS, "theme"), {"name": "Office Theme"})
    els = ET.SubElement(root, q(A_NS, "themeElements"))
    clr = ET.SubElement(els, q(A_NS, "clrScheme"), {"name": "Office"})
    sys_colors = [("dk1", "windowText", "000000"), ("lt1", "window", "FFFFFF")]
    for tag, val, last in sys_colors:
        el = ET.SubElement(clr, q(A_NS, tag))
        ET.SubElement(el, q(A_NS, "sysClr"), {"val": val, "lastClr": last})
    srgb_colors = [
        ("dk2", "1F497D"), ("lt2", "EEECE1"), ("accent1", "4F81BD"), ("accent2", "C0504D"),
        ("accent3", "9BBB59"), ("accent4", "8064A2"), ("accent5", "4BACC6"),
        ("accent6", "F79646"), ("hlink", "0000FF"), ("folHlink", "800080"),
    ]
    for tag, val in srgb_colors:
        el = ET.SubElement(clr, q(A_NS, tag))
        ET.SubElement(el, q(A_NS, "srgbClr"), {"val": val})
    fs = ET.SubElement(els, q(A_NS, "fontScheme"), {"name": "Office"})
    for tag in ("majorFont", "minorFont"):
        f = ET.SubElement(fs, q(A_NS, tag))
        ET.SubElement(f, q(A_NS, "latin"), {"typeface": "Calibri"})
        ET.SubElement(f, q(A_NS, "ea"), {"typeface": ""})
        ET.SubElement(f, q(A_NS, "cs"), {"typeface": ""})
    fmt = ET.SubElement(els, q(A_NS, "fmtScheme"), {"name": "Office"})
    fills = ET.SubElement(fmt, q(A_NS, "fillStyleLst"))
    for _ in range(3):
        sf = ET.SubElement(fills, q(A_NS, "solidFill"))
        ET.SubElement(sf, q(A_NS, "schemeClr"), {"val": "phClr"})
    lines = ET.SubElement(fmt, q(A_NS, "lnStyleLst"))
    for w in ("9525", "25400", "38100"):
        ln = ET.SubElement(lines, q(A_NS, "ln"), {"w": w})
        sf = ET.SubElement(ln, q(A_NS, "solidFill"))
        ET.SubElement(sf, q(A_NS, "schemeClr"), {"val": "phClr"})
        ET.SubElement(ln, q(A_NS, "prstDash"), {"val": "solid"})
    effects = ET.SubElement(fmt, q(A_NS, "effectStyleLst"))
    for _ in range(3):
        es = ET.SubElement(effects, q(A_NS, "effectStyle"))
        ET.SubElement(es, q(A_NS, "effectLst"))
    bgfills = ET.SubElement(fmt, q(A_NS, "bgFillStyleLst"))
    for _ in range(3):
        sf = ET.SubElement(bgfills, q(A_NS, "solidFill"))
        ET.SubElement(sf, q(A_NS, "schemeClr"), {"val": "phClr"})
    return _xml_bytes(root)


def _slide_master_xml() -> bytes:
    root = ET.Element(q(P_NS, "sldMaster"))
    csld = ET.SubElement(root, q(P_NS, "cSld"))
    csld.append(_sp_tree())
    ET.SubElement(root, q(P_NS, "clrMap"), {
        "bg1": "lt1", "tx1": "dk1", "bg2": "lt2", "tx2": "dk2",
        "accent1": "accent1", "accent2": "accent2", "accent3": "accent3",
        "accent4": "accent4", "accent5": "accent5", "accent6": "accent6",
        "hlink": "hlink", "folHlink": "folHlink",
    })
    lst = ET.SubElement(root, q(P_NS, "sldLayoutIdLst"))
    ET.SubElement(lst, q(P_NS, "sldLayoutId"), {"id": "2147483649", q(R_NS, "id"): "rId1"})
    txstyles = ET.SubElement(root, q(P_NS, "txStyles"))
    for tag in ("titleStyle", "bodyStyle", "otherStyle"):
        st = ET.SubElement(txstyles, q(P_NS, tag))
        lvl = ET.SubElement(st, q(A_NS, "lvl1pPr"))
        ET.SubElement(lvl, q(A_NS, "defRPr"), {"sz": "1800"})
    return _xml_bytes(root)


def _slide_layout_xml() -> bytes:
    root = ET.Element(q(P_NS, "sldLayout"), {"type": "blank", "preserve": "1"})
    csld = ET.SubElement(root, q(P_NS, "cSld"), {"name": "Blank"})
    csld.append(_sp_tree())
    ovr = ET.SubElement(root, q(P_NS, "clrMapOvr"))
    ET.SubElement(ovr, q(A_NS, "masterClrMapping"))
    return _xml_bytes(root)


def _notes_master_xml() -> bytes:
    root = ET.Element(q(P_NS, "notesMaster"))
    csld = ET.SubElement(root, q(P_NS, "cSld"))
    csld.append(_sp_tree())
    ET.SubElement(root, q(P_NS, "clrMap"), {
        "bg1": "lt1", "tx1": "dk1", "bg2": "lt2", "tx2": "dk2",
        "accent1": "accent1", "accent2": "accent2", "accent3": "accent3",
        "accent4": "accent4", "accent5": "accent5", "accent6": "accent6",
        "hlink": "hlink", "folHlink": "folHlink",
    })
    ns = ET.SubElement(root, q(P_NS, "notesStyle"))
    lvl = ET.SubElement(ns, q(A_NS, "lvl1pPr"))
    ET.SubElement(lvl, q(A_NS, "defRPr"), {"sz": "1200"})
    return _xml_bytes(root)


def _notes_slide_xml(paragraphs: list[str]) -> bytes:
    root = ET.Element(q(P_NS, "notes"))
    csld = ET.SubElement(root, q(P_NS, "cSld"))
    tree = _sp_tree()
    _p_shape(tree, 2, "Notes Placeholder 2", 685800, 4400550, 5486400, 3600450,
             paragraphs, ph="body", idx="1")
    csld.append(tree)
    ovr = ET.SubElement(root, q(P_NS, "clrMapOvr"))
    ET.SubElement(ovr, q(A_NS, "masterClrMapping"))
    return _xml_bytes(root)


def _pic_element(tree: ET.Element, rid: str) -> None:
    pic = ET.SubElement(tree, q(P_NS, "pic"))
    nv = ET.SubElement(pic, q(P_NS, "nvPicPr"))
    ET.SubElement(nv, q(P_NS, "cNvPr"), {"id": "20", "name": "P2 图片 image1.png"})
    cnv = ET.SubElement(nv, q(P_NS, "cNvPicPr"))
    ET.SubElement(cnv, q(A_NS, "picLocks"), {"noChangeAspect": "1"})
    ET.SubElement(nv, q(P_NS, "nvPr"))
    bf = ET.SubElement(pic, q(P_NS, "blipFill"))
    ET.SubElement(bf, q(A_NS, "blip"), {q(R_NS, "embed"): rid})
    st = ET.SubElement(bf, q(A_NS, "stretch"))
    ET.SubElement(st, q(A_NS, "fillRect"))
    sppr = ET.SubElement(pic, q(P_NS, "spPr"))
    _a_xfrm(sppr, 6000000, 1500000, 1828800, 1371600)
    g = ET.SubElement(sppr, q(A_NS, "prstGeom"), {"prst": "rect"})
    ET.SubElement(g, q(A_NS, "avLst"))


def _table_frame(tree: ET.Element, rows: list[list[str]]) -> None:
    gf = ET.SubElement(tree, q(P_NS, "graphicFrame"))
    nv = ET.SubElement(gf, q(P_NS, "nvGraphicFramePr"))
    ET.SubElement(nv, q(P_NS, "cNvPr"), {"id": "30", "name": "P2 表格"})
    cnv = ET.SubElement(nv, q(P_NS, "cNvGraphicFramePr"))
    ET.SubElement(cnv, q(A_NS, "graphicFrameLocks"), {"noGrp": "1"})
    ET.SubElement(nv, q(P_NS, "nvPr"))
    xfrm = ET.SubElement(gf, q(P_NS, "xfrm"))
    ET.SubElement(xfrm, q(A_NS, "off"), {"x": "457200", "y": "3600000"})
    ET.SubElement(xfrm, q(A_NS, "ext"), {"cx": "5486400", "cy": "1100000"})
    graphic = ET.SubElement(gf, q(A_NS, "graphic"))
    gd = ET.SubElement(graphic, q(A_NS, "graphicData"), {
        "uri": "http://schemas.openxmlformats.org/drawingml/2006/table",
    })
    tbl = ET.SubElement(gd, q(A_NS, "tbl"))
    ET.SubElement(tbl, q(A_NS, "tblPr"), {"firstRow": "1", "bandRow": "1"})
    grid = ET.SubElement(tbl, q(A_NS, "tblGrid"))
    for _ in rows[0]:
        ET.SubElement(grid, q(A_NS, "gridCol"), {"w": "1828800"})
    for row in rows:
        tr = ET.SubElement(tbl, q(A_NS, "tr"), {"h": "370840"})
        for cell in row:
            tc = ET.SubElement(tr, q(A_NS, "tc"))
            tx = ET.SubElement(tc, q(A_NS, "txBody"))
            ET.SubElement(tx, q(A_NS, "bodyPr"))
            ET.SubElement(tx, q(A_NS, "lstStyle"))
            p = ET.SubElement(tx, q(A_NS, "p"))
            r = ET.SubElement(p, q(A_NS, "r"))
            ET.SubElement(r, q(A_NS, "t")).text = cell
            ET.SubElement(tc, q(A_NS, "tcPr"))


def _slide_xml(index: int, rich: bool = False, transition: bool = False,
               blank: bool = False) -> bytes:
    root = ET.Element(q(P_NS, "sld"))
    csld = ET.SubElement(root, q(P_NS, "cSld"))
    tree = _sp_tree()
    if not blank:
        title = P1_TITLES[index - 1]
        _p_shape(tree, 2, f"Title {index}", 457200, 274638, 8229600, 1143000,
                 [title], ph="title")
        if index <= len(P1_BODIES):
            _p_shape(tree, 3, f"Body {index}", 457200, 1600200, 5000000, 1828800,
                     P1_BODIES[index - 1], ph="body", idx="1")
        else:
            _p_shape(tree, 3, "Extra Body", 457200, 1600200, 5000000, 1828800,
                     ["Extra slide body"], ph="body", idx="1")
    if rich and index == 1:
        _pic_element(tree, "rIdImg1")
        _table_frame(tree, [["名称", "数量", "备注"], ["苹果", "7", "表格中文"], ["梨", "9", "P2"]])
        _p_shape(tree, 40, "移动形状 A", 7400000, 3600000, 1500000, 800000,
                 ["形状甲"], geom="roundRect")
        _p_shape(tree, 41, "移动形状 B", 9200000, 4600000, 1800000, 1100000,
                 ["形状乙"], geom="ellipse")
    csld.append(tree)
    ovr = ET.SubElement(root, q(P_NS, "clrMapOvr"))
    ET.SubElement(ovr, q(A_NS, "masterClrMapping"))
    if transition:
        tr = ET.SubElement(root, q(P_NS, "transition"), {"spd": "med"})
        ET.SubElement(tr, q(P_NS, "fade"))
    return _xml_bytes(root)


def build_presentation(case: str = "P1", slide_order_mode="filename",
                       slide_order: list[int] | None = None) -> bytes:
    """Build a PPTX.  slide_order_mode may be 'filename'/'normal', 'shuffled'
    (slide2, slide3, slide1) or 'reverse'; slide_order may give 1-based indices.
    """
    case = case.upper()
    if case not in {"P0", "P1", "P2", "P3"}:
        raise ValueError(f"unsupported PowerPoint case: {case}")
    nslides = 1 if case == "P0" else 3

    if slide_order is not None:
        order = list(slide_order)
    elif slide_order_mode in ("filename", "normal"):
        order = list(range(1, nslides + 1))
    elif slide_order_mode == "shuffled":
        order = [2, 3, 1] if nslides == 3 else list(range(1, nslides + 1))
    elif slide_order_mode == "reverse":
        order = list(range(nslides, 0, -1))
    else:
        raise ValueError(f"unknown slide_order_mode: {slide_order_mode!r}")
    if sorted(order) != list(range(1, nslides + 1)):
        raise ValueError(f"slide_order must be a permutation of 1..{nslides}: {order}")

    rich = case in {"P2", "P3"}
    has_notes = case in {"P2", "P3"}
    parts: dict[str, bytes] = {}

    pres = ET.Element(q(P_NS, "presentation"))
    mlst = ET.SubElement(pres, q(P_NS, "sldMasterIdLst"))
    ET.SubElement(mlst, q(P_NS, "sldMasterId"), {"id": "2147483648", q(R_NS, "id"): "rId1"})

    # Relationship IDs are fixed by slide part number, independent of display order.
    pres_rels = [("rId1", RT_SLIDE_MASTER, "slideMasters/slideMaster1.xml")]
    slide_rids = {i: f"rId{i + 1}" for i in range(1, nslides + 1)}
    for i in range(1, nslides + 1):
        pres_rels.append((slide_rids[i], RT_SLIDE, f"slides/slide{i}.xml"))
    if has_notes:
        pres_rels.append(("rIdNotesMaster", RT_NOTES_MASTER, "notesMasters/notesMaster1.xml"))
        nm_lst = ET.SubElement(pres, q(P_NS, "notesMasterIdLst"))
        ET.SubElement(nm_lst, q(P_NS, "notesMasterId"), {q(R_NS, "id"): "rIdNotesMaster"})

    sldlst = ET.SubElement(pres, q(P_NS, "sldIdLst"))
    for pos, slide_num in enumerate(order):
        ET.SubElement(sldlst, q(P_NS, "sldId"), {
            "id": str(256 + pos), q(R_NS, "id"): slide_rids[slide_num],
        })
    ET.SubElement(pres, q(P_NS, "sldSz"), {
        "cx": "12192000", "cy": "6858000", "type": "screen16x9",
    })
    ET.SubElement(pres, q(P_NS, "notesSz"), {"cx": "6858000", "cy": "9144000"})

    overrides = {
        "ppt/presentation.xml": CT_PPTX,
        "ppt/slideMasters/slideMaster1.xml": CT_SLIDE_MASTER,
        "ppt/slideLayouts/slideLayout1.xml": CT_SLIDE_LAYOUT,
        "ppt/theme/theme1.xml": CT_THEME,
    }
    parts["_rels/.rels"] = _rels_xml([("rId1", RT_OFFICE_DOCUMENT, "ppt/presentation.xml")])
    parts["ppt/presentation.xml"] = _xml_bytes(pres)
    parts["ppt/_rels/presentation.xml.rels"] = _rels_xml(pres_rels)
    parts["ppt/slideMasters/slideMaster1.xml"] = _slide_master_xml()
    parts["ppt/slideMasters/_rels/slideMaster1.xml.rels"] = _rels_xml([
        ("rId1", RT_SLIDE_LAYOUT, "../slideLayouts/slideLayout1.xml"),
        ("rId2", RT_THEME, "../theme/theme1.xml"),
    ])
    parts["ppt/slideLayouts/slideLayout1.xml"] = _slide_layout_xml()
    parts["ppt/slideLayouts/_rels/slideLayout1.xml.rels"] = _rels_xml([
        ("rId1", RT_SLIDE_MASTER, "../slideMasters/slideMaster1.xml"),
    ])
    parts["ppt/theme/theme1.xml"] = _theme_xml()

    for i in range(1, nslides + 1):
        part = f"ppt/slides/slide{i}.xml"
        overrides[part] = CT_SLIDE
        parts[part] = _slide_xml(i, rich=rich, transition=(case == "P3" and i == 1),
                                 blank=(case == "P0"))
        srels = [("rIdLayout1", RT_SLIDE_LAYOUT, "../slideLayouts/slideLayout1.xml")]
        if rich and i == 1:
            srels.append(("rIdImg1", RT_IMAGE, "../media/image1.png"))
        if has_notes and i == 1:
            srels.append(("rIdNotes1", RT_NOTES_SLIDE, "../notesSlides/notesSlide1.xml"))
        parts[f"ppt/slides/_rels/slide{i}.xml.rels"] = _rels_xml(srels)

    if rich:
        parts["ppt/media/image1.png"] = make_png(4, 3)

    if has_notes:
        notes_text = ["备注页已知文本：Notes-Alpha-001", "Presenter note 中文备注"]
        parts["ppt/notesSlides/notesSlide1.xml"] = _notes_slide_xml(notes_text)
        parts["ppt/notesSlides/_rels/notesSlide1.xml.rels"] = _rels_xml([
            ("rId1", RT_NOTES_MASTER, "../notesMasters/notesMaster1.xml"),
            ("rId2", RT_SLIDE, "../slides/slide1.xml"),
        ])
        parts["ppt/notesMasters/notesMaster1.xml"] = _notes_master_xml()
        parts["ppt/notesMasters/_rels/notesMaster1.xml.rels"] = _rels_xml([
            ("rId1", RT_THEME, "../theme/theme2.xml"),
        ])
        parts["ppt/theme/theme2.xml"] = _theme_xml()
        overrides["ppt/notesSlides/notesSlide1.xml"] = CT_NOTES_SLIDE
        overrides["ppt/notesMasters/notesMaster1.xml"] = CT_NOTES_MASTER
        overrides["ppt/theme/theme2.xml"] = CT_THEME

    parts["[Content_Types].xml"] = _content_types(overrides)
    # Put [Content_Types].xml first in archive order for conventionality and determinism.
    ordered = {"[Content_Types].xml": parts["[Content_Types].xml"]}
    for k, v in parts.items():
        if k != "[Content_Types].xml":
            ordered[k] = v
    return _zip_bytes(ordered)


def build_pptx(case: str, slide_order_mode="filename", slide_order: list[int] | None = None) -> bytes:
    return build_presentation(case, slide_order_mode=slide_order_mode, slide_order=slide_order)


def generate_pptx_with_slide_order(path, case: str = "P1", slide_order_mode="shuffled",
                                   slide_order: list[int] | None = None) -> str:
    data = build_presentation(case, slide_order_mode=slide_order_mode, slide_order=slide_order)
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)
    return str(p.resolve())


# Deterministic zip mutations for negative fixtures ---------------------------

def rewrite_zip(data: bytes, replacements: dict[str, bytes | None],
                additions: dict[str, bytes] | None = None) -> bytes:
    """Repack ZIP replacing/removing (None) entries and adding new ones deterministically."""
    parts: dict[str, bytes] = {}
    seen: set[str] = set()
    with zipfile.ZipFile(io.BytesIO(data), "r") as zf:
        for info in zf.infolist():
            if info.is_dir():
                continue
            seen.add(info.filename)
            if info.filename in replacements:
                new = replacements[info.filename]
                if new is not None:
                    parts[info.filename] = new
            else:
                parts[info.filename] = zf.read(info)
    for name, payload in replacements.items():
        if name not in seen and payload is not None:
            parts[name] = payload
    for name, payload in (additions or {}).items():
        parts[name] = payload
    return _zip_bytes(parts)


def _add_relationship(rels_bytes: bytes, rid: str, rtype: str, target: str,
                      mode: str | None = None) -> bytes:
    root = ET.fromstring(rels_bytes)
    attrs = {"Id": rid, "Type": rtype, "Target": target}
    if mode:
        attrs["TargetMode"] = mode
    ET.SubElement(root, q(REL_NS, "Relationship"), attrs)
    return _xml_bytes(root, REL_NS)


def _negative_fixtures() -> dict[str, bytes]:
    out: dict[str, bytes] = {}
    w1 = build_docx("W1")
    w3 = build_docx("W3")
    w0 = build_docx("W0")
    out["W4_corrupt_zip"] = w0[: len(w0) // 3] + b"CORRUPTED-ZIP-TAIL"
    out["W4_missing_part"] = rewrite_zip(w3, {"word/media/image1.png": None})
    out["W4_bad_xml"] = rewrite_zip(w1, {"word/document.xml": b'<?xml version="1.0"?><w:document><w:body><w:p></w:document>'})
    with zipfile.ZipFile(io.BytesIO(w1)) as zf:
        wrels = zf.read("word/_rels/document.xml.rels")
    out["W4_traversal_rel"] = rewrite_zip(w1, {
        "word/_rels/document.xml.rels": _add_relationship(
            wrels, "rIdEscape", RT_HYPERLINK, "../../escape.xml",
        )
    })
    with zipfile.ZipFile(io.BytesIO(w0)) as zf:
        raw_parts = {n: zf.read(n) for n in zf.namelist() if n != "[Content_Types].xml"}
    out["W4_missing_ct"] = _zip_bytes(raw_parts)

    e1 = build_xlsx("E1")
    out["E4_corrupt_zip"] = b"PK\x03\x04broken-xlsx-negative-payload"
    out["E4_bad_sheet_xml"] = rewrite_zip(e1, {"xl/worksheets/sheet1.xml": b"<worksheet><sheetData></worksheet>"})
    with zipfile.ZipFile(io.BytesIO(e1)) as zf:
        srels = zf.read("xl/worksheets/_rels/sheet1.xml.rels") if "xl/worksheets/_rels/sheet1.xml.rels" in zf.namelist() else _rels_xml([])
    # Three .. segments from xl/worksheets/ escape the package root.
    out["E4_traversal_rel"] = rewrite_zip(e1, {
        "xl/worksheets/_rels/sheet1.xml.rels": _add_relationship(
            srels, "rIdEscape", RT_HYPERLINK, "../../../outside.xml",
        )
    })

    p0 = build_pptx("P0")
    out["P4_corrupt_zip"] = b"not a zip file at all -- P4 corrupt"
    out["P4_bad_slide_xml"] = rewrite_zip(p0, {"ppt/slides/slide1.xml": b'<p:sld xmlns:p="x"><broken>'})
    with zipfile.ZipFile(io.BytesIO(p0)) as zf:
        prels = zf.read("ppt/_rels/presentation.xml.rels")
    root = ET.fromstring(prels)
    for rel in root:
        if rel.get("Type") == RT_SLIDE:
            rel.set("Target", "slides/slideDoesNotExist.xml")
    out["P4_missing_slide"] = rewrite_zip(p0, {"ppt/_rels/presentation.xml.rels": _xml_bytes(root, REL_NS)})
    return out


POSITIVE_KEYS = [
    "W0", "W1", "W2", "W3", "W4",
    "E0", "E1", "E2", "E3",
    "P0", "P1", "P2", "P3",
]
NEGATIVE_KEYS = [
    "W4_corrupt_zip", "W4_missing_part", "W4_bad_xml", "W4_traversal_rel", "W4_missing_ct",
    "E4_corrupt_zip", "E4_bad_sheet_xml", "E4_traversal_rel",
    "P4_corrupt_zip", "P4_bad_slide_xml", "P4_missing_slide",
]


def _normalize_cases(cases) -> list[str]:
    if cases is None:
        return list(POSITIVE_KEYS + NEGATIVE_KEYS)
    requested = list(cases) if not isinstance(cases, str) else [c for c in cases.split(",") if c.strip()]
    out: list[str] = []
    for raw in requested:
        token = raw.strip()
        upper = token.upper()
        expanded: list[str]
        if upper in POSITIVE_KEYS:
            expanded = [upper]
        elif upper == "E4":
            expanded = [k for k in NEGATIVE_KEYS if k.startswith("E4_")]
        elif upper == "P4":
            expanded = [k for k in NEGATIVE_KEYS if k.startswith("P4_")]
        elif upper in NEGATIVE_KEYS:
            expanded = [upper]
        elif upper in {"W4_*", "ALL_NEGATIVE"}:
            expanded = list(NEGATIVE_KEYS) if upper == "ALL_NEGATIVE" else [k for k in NEGATIVE_KEYS if k.startswith("W4_")]
        else:
            raise ValueError(f"unknown fixture case: {token!r}")
        for k in expanded:
            if k not in out:
                out.append(k)
    return out


def generate_all(out_dir, cases=None, marker: str | None = None) -> dict[str, str]:
    """Generate fixtures under ``out_dir`` and return {case_key: absolute_path}.

    ``cases=None`` generates all positive keys and all negative keys.
    Otherwise pass an iterable/comma-separated string of exact keys; ``"E4"`` and
    ``"P4"`` expand to their negative families, while ``"W4"`` is the positive
    long-path document (use ``"W4_*"`` to select W4 negatives).  ``marker``
    optionally overrides the W1 unique-marker seed.
    """
    selected = _normalize_cases(cases)
    out = Path(out_dir).expanduser().resolve()
    out.mkdir(parents=True, exist_ok=True)
    negatives = _negative_fixtures()
    result: dict[str, str] = {}

    # Build positive blobs once (deterministic, no shared mutable state).
    positive_blobs: dict[str, tuple[str, bytes]] = {}
    for key in POSITIVE_KEYS:
        ext = "docx" if key.startswith("W") else "xlsx" if key.startswith("E") else "pptx"
        if key.startswith("W"):
            blob = build_docx(key, marker=(marker if key == "W1" else None))
        elif key.startswith("E"):
            blob = build_xlsx(key)
        else:
            blob = build_pptx(key)
        positive_blobs[key] = (ext, blob)

    neg_ext = {
        "W": "docx", "E": "xlsx", "P": "pptx",
    }
    for key in selected:
        if key in positive_blobs:
            ext, blob = positive_blobs[key]
            if key == "W4":
                deep = out / "W4"
                for level in range(1, 21):
                    deep = deep / f"长 路径 子目录层级 {level:02d}"
                path = deep / "W4_long_path.docx"
            else:
                path = out / f"{key}.{ext}"
        else:
            path = out / "negative" / f"{key}.{neg_ext[key[0]]}"
            blob = negatives[key]
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(blob)
        result[key] = str(path.resolve())
    return result


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="生成确定性的自建 OOXML 正反例样例（无宏、离线）")
    parser.add_argument("out_dir", help="输出目录")
    parser.add_argument("--only", default=None, help="逗号分隔样例键，如 W0,W1,E2,P3 或 W4_* / E4 / P4")
    args = parser.parse_args(argv)
    cases = args.only.split(",") if args.only else None
    try:
        result = generate_all(args.out_dir, cases=cases)
    except (ValueError, OSError) as exc:
        print(f"参数或输出错误: {exc}", file=sys.stderr)
        return 2
    print(json.dumps(result, ensure_ascii=False, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
