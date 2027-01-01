#!/usr/bin/env python3
"""Read-only OPC/OOXML structure validator and semantic summary extractor.

Pure Python standard library only.  Supports non-macro, unencrypted, offline
WordprocessingML (.docx), SpreadsheetML (.xlsx) and PresentationML (.pptx).

CLI:
    python3 tools/ooxml_check.py FILE [--expect-type docx|xlsx|pptx]
                                      [--expect-kind KIND] [--json]
Exit codes: 0 = all checks pass, 1 = structural/integrity check failed,
2 = command-line argument error.

Source-file protection: validate() hashes the file on disk before and after the
read-only inspection and verifies the inspected bytes match those hashes.
``source_sha256`` proves only that the source file was not modified during the
check.  It is NEVER used as a content-equality criterion for round-trips.

Semantic summaries (``validate()["semantic_summary"]`` and
``extract_summary()``) depend only on parsed XML element/attribute/text content
and media payload bytes.  XML serialization details (indentation/insignificant
whitespace between elements, XML declaration whitespace, namespace prefixes),
ZIP entry order, ZIP timestamps and compression method/level do not change
``semantic_summary``.  Formula ``<f>`` text and cached ``<v>`` values are kept in
separate fields; formulas are never calculated by this tool.
"""

from __future__ import annotations

import argparse
import datetime
import io
import json
import os
import posixpath
import re
import struct
import sys
import urllib.parse
import xml.etree.ElementTree as ET
import zipfile
import zlib

# Namespaces and content types ------------------------------------------------
W_NS = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
M_NS = "http://schemas.openxmlformats.org/officeDocument/2006/math"
S_NS = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
P_NS = "http://schemas.openxmlformats.org/presentationml/2006/main"
A_NS = "http://schemas.openxmlformats.org/drawingml/2006/main"
C_NS = "http://schemas.openxmlformats.org/drawingml/2006/chart"
R_NS = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
REL_NS = "http://schemas.openxmlformats.org/package/2006/relationships"
CT_NS = "http://schemas.openxmlformats.org/package/2006/content-types"

RT_BASE = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
RT_OFFICE_DOCUMENT = RT_BASE + "/officeDocument"
RT_HEADER = RT_BASE + "/header"
RT_FOOTER = RT_BASE + "/footer"
RT_IMAGE = RT_BASE + "/image"
RT_WORKSHEET = RT_BASE + "/worksheet"
RT_SHARED_STRINGS = RT_BASE + "/sharedStrings"
RT_DRAWING = RT_BASE + "/drawing"
RT_CHART = RT_BASE + "/chart"
RT_SLIDE = RT_BASE + "/slide"
RT_SLIDE_LAYOUT = RT_BASE + "/slideLayout"
RT_NOTES_SLIDE = RT_BASE + "/notesSlide"
RT_STYLES = RT_BASE + "/styles"

CT_MAIN = {
    "docx": "application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml",
    "xlsx": "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml",
    "pptx": "application/vnd.openxmlformats-officedocument.presentationml.presentation.main+xml",
}
CT_TO_KIND = {v: k for k, v in CT_MAIN.items()}
CT_X_SHEET = "application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"
CT_X_STYLES = "application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"
CT_X_SST = "application/vnd.openxmlformats-officedocument.spreadsheetml.sharedStrings+xml"
CT_SLIDE = "application/vnd.openxmlformats-officedocument.presentationml.slide+xml"
CT_CHART = "application/vnd.openxmlformats-officedocument.drawingml.chart+xml"

EXPECTED_ROOT_TAG = {
    "docx": f"{{{W_NS}}}document",
    "xlsx": f"{{{S_NS}}}workbook",
    "pptx": f"{{{P_NS}}}presentation",
}

W_P = f"{{{W_NS}}}p"
W_T = f"{{{W_NS}}}t"
W_TBL = f"{{{W_NS}}}tbl"
W_TR = f"{{{W_NS}}}tr"
W_TC = f"{{{W_NS}}}tc"
W_R = f"{{{W_NS}}}r"
S_C = f"{{{S_NS}}}c"
S_V = f"{{{S_NS}}}v"
S_F = f"{{{S_NS}}}f"
S_T = f"{{{S_NS}}}t"
S_SI = f"{{{S_NS}}}si"
P_SP = f"{{{P_NS}}}sp"
A_T = f"{{{A_NS}}}t"

R_ID_ATTRS = (f"{{{R_NS}}}id", f"{{{R_NS}}}embed", f"{{{R_NS}}}link")
ENTITY_RE_BYTES = re.compile(rb"<!\s*ENTITY\b", re.IGNORECASE)
ENTITY_RE_TEXT = re.compile(r"<!\s*ENTITY\b", re.IGNORECASE)
BUILTIN_DATE_NUMFMTS = set(range(14, 23)) | {45, 46, 47}


def _q(ns: str, tag: str) -> str:
    return f"{{{ns}}}{tag}"


def _sha256_bytes(data: bytes) -> str:
    import hashlib
    return hashlib.sha256(data).hexdigest()


def _sha256_file(path: str) -> str:
    import hashlib
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            block = f.read(1024 * 1024)
            if not block:
                break
            h.update(block)
    return h.hexdigest()


def _has_entity_decl(data: bytes) -> bool:
    if ENTITY_RE_BYTES.search(data):
        return True
    if data.startswith((b"\xff\xfe", b"\xfe\xff")):
        try:
            return bool(ENTITY_RE_TEXT.search(data.decode("utf-16")))
        except UnicodeDecodeError:
            return False
    return bool(ENTITY_RE_TEXT.search(data.decode("utf-8", errors="ignore")))


def _rels_part_for_source(source_part: str) -> str:
    if not source_part:
        return "_rels/.rels"
    directory = posixpath.dirname(source_part)
    base = posixpath.basename(source_part)
    return f"{directory}/_rels/{base}.rels" if directory else f"_rels/{base}.rels"


def _source_for_rels_part(rels_part: str) -> str | None:
    if rels_part == "_rels/.rels":
        return ""
    parent = posixpath.dirname(rels_part)  # .../_rels
    if posixpath.basename(parent) != "_rels" or not rels_part.endswith(".rels"):
        return None
    grand = posixpath.dirname(parent)
    name = posixpath.basename(rels_part)[:-5]  # strip ".rels"
    if not name or name.startswith("."):
        return None
    return f"{grand}/{name}" if grand else name


def _resolve_internal_target(source_part: str, target: str) -> tuple[str | None, str | None]:
    """Resolve an OPC internal Target relative to the source part directory.

    Returns (normalized_package_part_path, None) or (None, reason).
    """
    if not target or not target.strip():
        return None, "内部 Target 为空"
    raw = target.strip()
    if "\\" in raw:
        return None, f"内部 Target 含反斜杠: {target!r}"
    if any(ord(ch) < 32 or ord(ch) == 127 for ch in raw):
        return None, f"内部 Target 含控制字符: {target!r}"

    decoded = raw
    for _ in range(4):
        nxt = urllib.parse.unquote(decoded)
        if nxt == decoded:
            break
        decoded = nxt
    if "\\" in decoded:
        return None, f"内部 Target 百分号解码后含反斜杠: {target!r}"
    if "\x00" in decoded or any(ord(ch) < 32 for ch in decoded):
        return None, f"内部 Target 解码后含 NUL/控制字符: {target!r}"

    try:
        split = urllib.parse.urlsplit(decoded)
    except ValueError as exc:
        return None, f"内部 Target URI 解析失败: {target!r} ({exc})"
    if split.scheme:
        return None, f"内部关系 Target 带 URI scheme（应使用 TargetMode=External）: {target!r}"
    path_part = split.path
    if not path_part:
        return None, f"内部 Target 缺少部件路径: {target!r}"

    if path_part.startswith("/"):
        # Package-absolute path: anchored at package root, cannot go above it.
        normalized = posixpath.normpath(path_part).lstrip("/")
    else:
        base_dir = posixpath.dirname(source_part) if source_part else ""
        combined = posixpath.join(base_dir, path_part)
        normalized = posixpath.normpath(combined)
    if normalized in ("", ".", "..") or normalized.startswith("../") or normalized.startswith("/"):
        return None, f"内部 Target 越出包根目录: {target!r}（源部件 {source_part or '/'}）"
    if any(seg in ("", ".", "..") for seg in normalized.split("/")):
        return None, f"内部 Target 规范化后含异常路径段: {target!r}"
    return normalized, None


def _safe_zip_name(name: str, is_dir: bool) -> tuple[str | None, str | None]:
    if not name or name.startswith("/") or name.startswith("\\") or "\\" in name:
        return None, f"ZIP entry 名为绝对路径或含反斜杠: {name!r}"
    body = name[:-1] if is_dir and name.endswith("/") else name
    norm = posixpath.normpath(body)
    if norm in ("", ".", "..") or norm.startswith("../") or norm.startswith("/"):
        return None, f"ZIP entry 名越出包根目录: {name!r}"
    if any(seg in ("", ".", "..") for seg in norm.split("/")):
        return None, f"ZIP entry 名含异常路径段: {name!r}"
    return norm, None


def _w_p_text(p: ET.Element) -> str:
    return "".join(t.text or "" for t in p.iter(W_T))


def _a_p_text(p: ET.Element) -> str:
    return "".join(t.text or "" for t in p.iter(A_T))


def _is_on(rpr: ET.Element | None, tag: str) -> bool:
    if rpr is None:
        return False
    el = rpr.find(f"{{{W_NS}}}{tag}")
    if el is None:
        return False
    val = el.get(f"{{{W_NS}}}val")
    return val not in ("0", "false", "off")


class _Context:
    def __init__(self) -> None:
        self.blobs: dict[str, bytes] = {}
        self.file_names: set[str] = set()
        self.entries: list[str] = []
        self.xml_roots: dict[str, ET.Element] = {}
        self.rels_by_source: dict[str, dict] = {}
        self.defaults: dict[str, str] = {}
        self.overrides: dict[str, str] = {}
        self.main_part: str | None = None
        self.kind: str | None = None
        self.sst_strings: list[str] = []
        self.external_rels: list[dict] = []
        self.source_sha_before: str | None = None
        self.source_sha_after_read: str | None = None
        self.data_sha256: str | None = None
        self.zip_opened: bool = False

    def content_type_of(self, part: str) -> str | None:
        if part in self.overrides:
            return self.overrides[part]
        base = posixpath.basename(part)
        if "." in base:
            ext = base.rsplit(".", 1)[1].lower()
            return self.defaults.get(ext)
        return None

    def rel_for_rid(self, source_part: str, rid: str) -> dict | None:
        rels = self.rels_by_source.get(source_part)
        if not rels:
            return None
        return rels["by_id"].get(rid)


def _collect(path: str, add_error, add_warning) -> tuple[_Context, str | None]:
    """Read ZIP/XML/rels and perform ZIP, XML, CT and relationship checks."""
    ctx = _Context()
    sha_before: str | None = None
    try:
        sha_before = _sha256_file(path)
    except OSError as exc:
        add_error("not_file", f"无法读取文件以计算 SHA-256: {exc}", path)
        return ctx, None

    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as exc:
        add_error("not_file", f"无法以只读方式打开文件: {exc}", path)
        return ctx, sha_before

    ctx.data_sha256 = _sha256_bytes(data)
    try:
        ctx.source_sha_after_read = _sha256_file(path)
    except OSError:
        ctx.source_sha_after_read = sha_before

    try:
        zf = zipfile.ZipFile(io.BytesIO(data), mode="r")
    except (zipfile.BadZipFile, EOFError, OSError) as exc:
        add_error("not_zip", f"文件不是有效的 ZIP/OOXML 包: {exc}", path)
        return ctx, sha_before

    ctx.source_sha_before = sha_before
    ctx.zip_opened = True

    with zf:
        infos = zf.infolist()
        name_counts: dict[str, int] = {}
        norm_file_seen: dict[str, str] = {}
        encrypted: set[str] = set()

        for info in infos:
            is_dir = info.is_dir() or info.filename.endswith("/")
            norm, err = _safe_zip_name(info.filename, is_dir)
            if err:
                add_error("unsafe_target", err, info.filename)
                continue
            if is_dir:
                continue
            name_counts[info.filename] = name_counts.get(info.filename, 0) + 1
            if name_counts[info.filename] == 2:
                add_error("duplicate_entry", f"ZIP 内存在重复 entry 名: {info.filename}", info.filename)
            prev = norm_file_seen.get(norm)
            if prev is not None and prev != info.filename:
                add_error("duplicate_entry", f"ZIP entry 规范化后重名: {prev} 与 {info.filename}", info.filename)
            norm_file_seen[norm] = info.filename
            if info.flag_bits & 0x1:
                encrypted.add(info.filename)
                add_error("encrypted_entry", f"ZIP entry 设置了加密标志位（首版仅支持未加密文档）: {info.filename}", info.filename)

        ctx.file_names = set(norm_file_seen.values())
        ctx.entries = sorted(ctx.file_names)

        # testzip() checks CRC-32 and decompression of every entry.
        try:
            bad_name = zf.testzip()
            if bad_name is not None:
                add_error("bad_crc", f"ZIP CRC/解压校验失败，首个损坏 entry: {bad_name}", bad_name)
        except RuntimeError as exc:
            add_error("encrypted_entry", f"ZIP 条目需要密码或为加密条目: {exc}")
        except (zipfile.BadZipFile, EOFError, OSError, zlib.error) as exc:
            msg = str(exc)
            if "crc" in msg.lower():
                add_error("bad_crc", f"ZIP CRC-32 校验失败: {exc}")
            else:
                add_error("not_zip", f"ZIP 数据损坏，无法完整解压: {exc}")

        for info in infos:
            if info.is_dir() or info.filename.endswith("/"):
                continue
            if info.filename in encrypted or info.filename not in ctx.file_names:
                continue
            try:
                ctx.blobs[info.filename] = zf.read(info)
            except RuntimeError as exc:
                add_error("encrypted_entry", f"读取加密 ZIP 条目失败: {exc}", info.filename)
            except Exception as exc:
                add_error("bad_crc", f"读取 ZIP 条目失败（CRC/压缩流损坏）: {info.filename}: {exc}", info.filename)

    # XML parsing with explicit entity-declaration ban (anti-XXE).
    xml_candidates = [
        n for n in ctx.entries
        if n == "[Content_Types].xml" or n.lower().endswith(".xml") or n.lower().endswith(".rels")
    ]
    for name in xml_candidates:
        blob = ctx.blobs.get(name)
        if blob is None:
            continue
        if _has_entity_decl(blob):
            add_error("xml_entity_forbidden", f"XML 含 <!ENTITY 声明，禁止实体定义以防 XXE: {name}", name)
            if name.lower().endswith(".rels"):
                add_error("bad_relationships", f"关系文件 XML 非法（实体声明）: {name}", name)
            continue
        try:
            ctx.xml_roots[name] = ET.fromstring(blob)
        except ET.ParseError as exc:
            add_error("malformed_xml", f"XML 解析失败 {name}: {exc}", name)
            if name.lower().endswith(".rels"):
                add_error("bad_relationships", f"关系文件 XML 格式错误: {name}: {exc}", name)
            if name == "[Content_Types].xml":
                add_error("bad_content_types", f"[Content_Types].xml XML 格式错误: {exc}", name)

    # Content types ----------------------------------------------------------
    ct_name = "[Content_Types].xml"
    if ct_name not in ctx.file_names:
        add_error("missing_content_types", "缺少 [Content_Types].xml 部件")
    else:
        ct_root = ctx.xml_roots.get(ct_name)
        if ct_root is not None:
            if ct_root.tag != f"{{{CT_NS}}}Types":
                add_error("bad_content_types", f"[Content_Types].xml 根标签错误: {ct_root.tag}", ct_name)
            for child in list(ct_root):
                if child.tag == f"{{{CT_NS}}}Default":
                    ext = (child.get("Extension") or "").strip().lstrip(".").lower()
                    ctype = (child.get("ContentType") or "").strip()
                    if not ext or not ctype:
                        add_error("bad_content_types", f"Default 缺少 Extension 或 ContentType: {child.attrib}", ct_name)
                    elif ext in ctx.defaults and ctx.defaults[ext] != ctype:
                        add_error("bad_content_types", f"重复的 Default 扩展名定义: {ext}", ct_name)
                    else:
                        ctx.defaults[ext] = ctype
                elif child.tag == f"{{{CT_NS}}}Override":
                    part_name_raw = (child.get("PartName") or "").strip()
                    ctype = (child.get("ContentType") or "").strip()
                    part_name = urllib.parse.unquote(part_name_raw.lstrip("/"))
                    if not part_name_raw or not ctype or not part_name or part_name == ".." or part_name.startswith("../") or "\\" in part_name:
                        add_error("bad_content_types", f"非法 Override PartName 或空 ContentType: {child.attrib}", ct_name)
                    elif part_name in ctx.overrides and ctx.overrides[part_name] != ctype:
                        add_error("bad_content_types", f"重复的 Override PartName: {part_name}", ct_name)
                    else:
                        ctx.overrides[part_name] = ctype

    # Relationships ----------------------------------------------------------
    rels_parts = [n for n in ctx.entries if n == "_rels/.rels" or n.lower().endswith(".rels")]
    if "_rels/.rels" not in ctx.file_names:
        add_error("missing_root_rel", "包根缺少 _rels/.rels 关系文件")

    external_records: list[dict] = []
    ctx.external_rels = external_records  # type: ignore[attr-defined]

    for rp in sorted(rels_parts):
        source_part = _source_for_rels_part(rp)
        if source_part is None:
            add_error("bad_relationships", f"非标准 OPC 关系部件路径: {rp}", rp)
            continue
        if source_part and source_part not in ctx.file_names:
            add_error("unresolved_target", f"关系文件对应的源部件不存在: {source_part}（来自 {rp}）", rp)
        root = ctx.xml_roots.get(rp)
        entry = {"path": rp, "source": source_part, "rels": [], "by_id": {}}
        ctx.rels_by_source[source_part] = entry
        if root is None:
            continue  # parse/entity failure already reported
        if root.tag != f"{{{REL_NS}}}Relationships":
            add_error("bad_relationships", f"关系文件根标签错误 {rp}: {root.tag}", rp)
            continue
        seen_ids: set[str] = set()
        for rel_el in list(root):
            if rel_el.tag != f"{{{REL_NS}}}Relationship":
                continue
            rid = (rel_el.get("Id") or "").strip()
            rtype = (rel_el.get("Type") or "").strip()
            target = rel_el.get("Target") or ""
            mode = rel_el.get("TargetMode") or "Internal"
            if not rid or not rtype or not target.strip():
                add_error("bad_relationships", f"Relationship 缺少非空 Id/Type/Target: {rel_el.attrib}（{rp}）", rp)
                continue
            if rid in seen_ids:
                add_error("bad_relationships", f"同一关系文件中 Id 重复: {rid}（{rp}）", rp)
            seen_ids.add(rid)
            if mode not in ("Internal", "External"):
                add_error("bad_relationships", f"非法 TargetMode={mode!r}（{rp} Id={rid}）", rp)
                continue
            is_external = mode == "External"
            rec = {
                "id": rid, "type": rtype, "target": target, "mode": mode,
                "external": is_external, "resolved": None, "source": source_part,
            }
            entry["rels"].append(rec)
            if rid not in entry["by_id"]:
                entry["by_id"][rid] = rec

            if is_external:
                external_records.append({
                    "source": source_part, "id": rid, "type": rtype, "target": target,
                })
                if target.strip().lower().startswith("file:"):
                    add_error("unsafe_target", f"外部关系 Target 指向本地 file: 路径，已拒绝（不读取）: {target}", rp)
                    add_warning(f"已拒绝本地外部关系 file: Target（{rp}，Id={rid}）")
                # External http/https hyperlinks are only recorded, never fetched.
                continue

            resolved, reason = _resolve_internal_target(source_part, target)
            if reason:
                add_error("unsafe_target", reason + f"（{rp}，Id={rid}）", rp)
                continue
            rec["resolved"] = resolved
            if resolved not in ctx.file_names:
                add_error("unresolved_target", f"内部关系目标不存在: {source_part or '/'} -> {target!r}（解析为 {resolved}，见 {rp}）", resolved)
    return ctx, sha_before


def _check_dangling_rids(ctx: _Context, add_error) -> None:
    for part in sorted(ctx.xml_roots):
        if part == "[Content_Types].xml" or part.lower().endswith(".rels"):
            continue
        root = ctx.xml_roots[part]
        rels = ctx.rels_by_source.get(part)
        ids = set(rels["by_id"].keys()) if rels else set()
        for el in root.iter():
            for attr in R_ID_ATTRS:
                val = el.get(attr)
                if val is not None:
                    rid = val.strip()
                    if not rid or rid not in ids:
                        local = attr.rsplit("}", 1)[-1]
                        add_error("unresolved_rid", f"部件 {part} 中 {local}={rid!r} 在对应 .rels 中不存在（悬空关系 ID）", part)


def _check_content_types_and_main(ctx: _Context, expected_type: str | None, add_error) -> None:
    if expected_type is not None and expected_type not in CT_MAIN:
        add_error("bad_parameter", f"expected_type 必须是 docx/xlsx/pptx 之一，收到: {expected_type!r}")
        return

    root_rels = ctx.rels_by_source.get("")
    office_rels = []
    if root_rels:
        office_rels = [r for r in root_rels["rels"] if r["type"] == RT_OFFICE_DOCUMENT and not r["external"]]
    if not office_rels:
        add_error("missing_main_part", "_rels/.rels 中缺少 officeDocument 类型的主部件关系")
        return
    if len(office_rels) > 1:
        add_error("bad_relationships", "_rels/.rels 中存在多个内部 officeDocument 关系")

    main_rel = office_rels[0]
    main_target = main_rel["resolved"]
    main_part = main_target or posixpath.normpath(main_rel["target"].lstrip("/"))
    ctx.main_part = main_part
    if main_target is None or main_target not in ctx.file_names:
        add_error("missing_main_part", f"officeDocument 主部件不存在于 ZIP 中: {main_rel['target']}（解析为 {main_part}）", main_part)

    ctype = ctx.content_type_of(main_part) if main_part else None
    if ctype in CT_TO_KIND:
        ctx.kind = CT_TO_KIND[ctype]
    elif main_part:
        top = main_part.split("/", 1)[0]
        ctx.kind = {"word": "docx", "xl": "xlsx", "ppt": "pptx"}.get(top)

    if expected_type is not None:
        if ctx.kind is not None and ctx.kind != expected_type:
            add_error("wrong_content_type", f"文档类型与期望不符：实际 {ctx.kind}，期望 {expected_type}")
        elif ctx.kind is None:
            ctx.kind = expected_type

    if main_part and main_part in ctx.file_names:
        expected_ct = CT_MAIN[ctx.kind] if ctx.kind in CT_MAIN else None
        if expected_ct is None or ctype != expected_ct:
            add_error(
                "wrong_content_type",
                f"主部件 {main_part} 的 ContentType={ctype!r} 与期望主类型 {expected_ct!r} 不一致（或缺少 Override）",
                main_part,
            )
        root = ctx.xml_roots.get(main_part)
        if root is not None and ctx.kind in EXPECTED_ROOT_TAG and root.tag != EXPECTED_ROOT_TAG[ctx.kind]:
            add_error("bad_main_root", f"主部件根标签/命名空间错误: {root.tag}（期望 {EXPECTED_ROOT_TAG[ctx.kind]}）", main_part)


def _find_related_part(ctx: _Context, source_part: str, rel_type: str) -> list[str]:
    entry = ctx.rels_by_source.get(source_part)
    if not entry:
        return []
    out = []
    for r in entry["rels"]:
        if r["type"] == rel_type and not r["external"] and r["resolved"] in ctx.file_names:
            out.append(r["resolved"])
    return out


def _check_spreadsheet(ctx: _Context, add_error) -> None:
    main_part = ctx.main_part or ""
    wb = ctx.xml_roots.get(main_part)
    rels = ctx.rels_by_source.get(main_part, {"rels": []})

    sst_part = None
    for r in rels["rels"]:
        if r["type"] == RT_SHARED_STRINGS and not r["external"] and r["resolved"] in ctx.file_names:
            sst_part = r["resolved"]
            break
    if sst_part is None and "xl/sharedStrings.xml" in ctx.file_names:
        sst_part = "xl/sharedStrings.xml"

    sst_strings: list[str] = []
    if sst_part and sst_part in ctx.xml_roots:
        sst_root = ctx.xml_roots[sst_part]
        for si in sst_root.iter(S_SI):
            sst_strings.append("".join(t.text or "" for t in si.iter(S_T)))
    ctx.sst_strings = sst_strings  # type: ignore[attr-defined]

    sheet_parts: list[str] = []
    if wb is not None:
        for sh in wb.iter(f"{{{S_NS}}}sheet"):
            rid = sh.get(f"{{{R_NS}}}id") or ""
            rel = ctx.rel_for_rid(main_part, rid)
            if rel and not rel["external"] and rel["resolved"] not in ctx.file_names:
                add_error("missing_xml", f"工作簿工作表目标 XML 缺失: {sh.get('name')} -> {rel['target']}", rel["resolved"])
            if rel and rel["resolved"] in ctx.file_names and rel["resolved"] not in sheet_parts:
                sheet_parts.append(rel["resolved"])
    for name in ctx.entries:
        if ctx.content_type_of(name) == CT_X_SHEET and name not in sheet_parts:
            sheet_parts.append(name)

    for sp in sheet_parts:
        root = ctx.xml_roots.get(sp)
        if root is None:
            continue
        for c in root.iter(S_C):
            ref = c.get("r") or "?"
            f = c.find(S_F)
            if f is not None and not (f.text or "").strip():
                # Shared-formula follower cells legitimately use <f t="shared" si="N"/>.
                if f.get("t") != "shared":
                    add_error("empty_formula", f"公式单元格缺少非空公式文本 <f>: {sp}!{ref}", sp)
            if (c.get("t") or "") == "s":
                v = c.find(S_V)
                raw = (v.text or "").strip() if v is not None and v.text is not None else None
                ok = False
                if raw is not None and sst_part is not None and (sst_part in ctx.xml_roots):
                    try:
                        idx = int(raw)
                        ok = 0 <= idx < len(sst_strings) and raw.lstrip("+") == str(idx)
                    except ValueError:
                        ok = False
                if not ok:
                    add_error("invalid_shared_string_index", f"共享字符串索引越界或无效: {sp}!{ref} 的 <v>={raw!r}（字符串表长度 {len(sst_strings)}）", sp)


def _check_presentation(ctx: _Context, add_error) -> None:
    main_part = ctx.main_part or ""
    pres = ctx.xml_roots.get(main_part)
    if pres is None:
        return
    sld_ids = list(pres.iter(f"{{{P_NS}}}sldId"))
    for sld in sld_ids:
        rid = (sld.get(f"{{{R_NS}}}id") or "").strip()
        rel = ctx.rel_for_rid(main_part, rid)
        if rel is None:
            add_error("missing_slide_part", f"p:sldIdLst 引用的 r:id 在演示文稿关系中不存在: {rid!r}，无法定位 slide 部件", main_part)
            continue
        if rel["external"]:
            add_error("missing_slide_part", f"幻灯片关系不能是外部 TargetMode=External: {rel['target']}", main_part)
            continue
        target = rel["resolved"]
        if target is None or target not in ctx.file_names:
            add_error("missing_slide_part", f"关系指向的 slide 部件不存在: rId={rid} target={rel['target']!r} -> {target}", target or main_part)
        else:
            sroot = ctx.xml_roots.get(target)
            if sroot is not None and sroot.tag != f"{{{P_NS}}}sld":
                add_error("bad_slide_part", f"幻灯片部件根标签不是 p:sld: {target} ({sroot.tag})", target)


def _image_entries(ctx: _Context) -> list[dict]:
    out = []
    for name in sorted(ctx.blobs):
        ctype = ctx.content_type_of(name) or ""
        ext = name.rsplit(".", 1)[-1].lower() if "." in name else ""
        if ctype.startswith("image/") or ext in {"png", "jpg", "jpeg", "gif", "bmp", "emf", "wmf", "svg"}:
            data = ctx.blobs[name]
            item = {"part": name, "size": len(data), "sha256": _sha256_bytes(data)}
            if data.startswith(b"\x89PNG\r\n\x1a\n") and len(data) >= 24 and data[12:16] == b"IHDR":
                w, h = struct.unpack(">II", data[16:24])
                item["width"] = w
                item["height"] = h
            out.append(item)
    return out


def _styles_info(ctx: _Context, main_part: str) -> tuple[dict[str, str], list[int]]:
    numfmts: dict[str, str] = {}
    xfs: list[int] = []
    style_parts = _find_related_part(ctx, main_part, RT_STYLES)
    if not style_parts and "xl/styles.xml" in ctx.file_names:
        style_parts = ["xl/styles.xml"]
    root = ctx.xml_roots.get(style_parts[0]) if style_parts else None
    if root is not None:
        for nf in root.iter(f"{{{S_NS}}}numFmt"):
            fid = nf.get("numFmtId") or ""
            code = nf.get("formatCode") or ""
            if fid:
                numfmts[fid] = code
        cellxfs = root.find(f"{{{S_NS}}}cellXfs")
        if cellxfs is not None:
            for xf in cellxfs.findall(f"{{{S_NS}}}xf"):
                try:
                    xfs.append(int(xf.get("numFmtId") or "0"))
                except ValueError:
                    xfs.append(0)
    return numfmts, xfs


def _number_fmt_kind(num_fmt_id: int | None, num_fmt_code: str | None) -> str:
    code = num_fmt_code or ""
    cleaned = re.sub(r'"[^"]*"|\[[^\]]*\]', "", code.lower())
    if num_fmt_id in BUILTIN_DATE_NUMFMTS or "y" in cleaned or "d" in cleaned:
        return "date"
    if "¥" in code or "￥" in code or "$" in code or "currency" in code.lower():
        return "currency"
    return "general"


def _num_value(raw: str):
    s = raw.strip()
    try:
        if re.fullmatch(r"[+-]?\d+", s):
            return int(s)
        return float(s)
    except ValueError:
        return s


def _excel_summary(ctx: _Context) -> dict:
    main_part = ctx.main_part or ""
    wb = ctx.xml_roots.get(main_part)
    numfmts, xfs = _styles_info(ctx, main_part)
    sst = getattr(ctx, "sst_strings", [])
    sheets_out = []
    formulas_flat = []
    formula_texts = []

    if wb is not None:
        for sh in wb.iter(f"{{{S_NS}}}sheet"):
            name = sh.get("name") or ""
            rid = sh.get(f"{{{R_NS}}}id") or ""
            rel = ctx.rel_for_rid(main_part, rid)
            target = rel["resolved"] if rel else None
            sheet_info = {
                "name": name, "part": target, "cells": {}, "merges": [],
                "auto_filter": None, "freeze": None, "drawings": [],
                "charts": [], "images": [],
            }
            root = ctx.xml_roots.get(target) if target else None
            if root is not None and root.tag == f"{{{S_NS}}}worksheet":
                # Cell map ordered by (row, col) for readability; dict equality ignores order.
                cells = sorted(
                    (c for c in root.iter(S_C) if c.get("r")),
                    key=lambda c: _cell_ref_key(c.get("r", "A1")),
                )
                for c in cells:
                    ref = c.get("r")
                    t = c.get("t")
                    v = c.find(S_V)
                    raw_v = v.text if v is not None and v.text is not None else None
                    f_el = c.find(S_F)
                    formula = (f_el.text or "").strip() if f_el is not None else None
                    try:
                        s_idx = int(c.get("s") or "0")
                    except ValueError:
                        s_idx = 0
                    num_fmt_id = xfs[s_idx] if 0 <= s_idx < len(xfs) else None
                    num_fmt_code = numfmts.get(str(num_fmt_id)) if num_fmt_id is not None else None
                    fmt_kind = _number_fmt_kind(num_fmt_id, num_fmt_code)

                    if f_el is not None:
                        if t == "str":
                            ctype_kind = "text"
                        elif raw_v is None:
                            ctype_kind = "blank"
                        else:
                            ctype_kind = fmt_kind if fmt_kind in ("date", "currency") else "number"
                        value = _num_value(raw_v) if ctype_kind in ("number", "currency", "date") and raw_v is not None else raw_v
                    elif t == "s":
                        try:
                            idx = int(raw_v) if raw_v is not None else -1
                        except ValueError:
                            idx = -1
                        value = sst[idx] if 0 <= idx < len(sst) else None
                        ctype_kind = "text"
                    elif t == "inlineStr":
                        is_el = c.find(f"{{{S_NS}}}is")
                        value = "".join(x.text or "" for x in is_el.iter(S_T)) if is_el is not None else ""
                        ctype_kind = "text"
                    elif t == "str":
                        value = raw_v
                        ctype_kind = "text"
                    elif t == "b":
                        value = (raw_v == "1") if raw_v is not None else None
                        ctype_kind = "boolean" if raw_v is not None else "blank"
                    elif t == "e":
                        value = raw_v
                        ctype_kind = "error"
                    elif raw_v is None:
                        value = None
                        ctype_kind = "blank"
                    else:
                        value = _num_value(raw_v)
                        ctype_kind = fmt_kind if fmt_kind in ("date", "currency") else "number"
                        if ctype_kind == "date":
                            value, _serial = _excel_date(raw_v)

                    date_serial = None
                    if ctype_kind == "date" and raw_v is not None:
                        value, date_serial = _excel_date(raw_v)

                    cell_info = {
                        "type": ctype_kind,
                        "value": value,
                        "raw": raw_v,
                        "formula": formula,
                        "cached": raw_v,
                        "cached_value": raw_v,
                        "style": s_idx,
                        "numFmtId": num_fmt_id,
                        "numFmt": num_fmt_code,
                        "raw_type": t,
                    }
                    if date_serial is not None:
                        cell_info["date_serial"] = date_serial
                    sheet_info["cells"][ref] = cell_info
                    if formula is not None and (f_el is not None) and formula:
                        frec = {
                            "sheet": name, "cell": ref, "formula": formula,
                            "cached": raw_v, "cached_value": raw_v,
                        }
                        formulas_flat.append(frec)
                        formula_texts.append(formula)

                for mc in root.iter(f"{{{S_NS}}}mergeCell"):
                    ref = mc.get("ref")
                    if ref:
                        sheet_info["merges"].append(ref)
                af = root.find(f"{{{S_NS}}}autoFilter")
                if af is not None:
                    sheet_info["auto_filter"] = af.get("ref")
                pane = root.find(f".//{{{S_NS}}}pane")
                if pane is not None:
                    sheet_info["freeze"] = dict(sorted(pane.attrib.items()))

                drawing_targets = _find_related_part(ctx, target, RT_DRAWING) if target else []
                sheet_info["drawings"] = sorted(drawing_targets)
                chart_parts: set[str] = set()
                image_parts: set[str] = set()
                for dp in drawing_targets:
                    chart_parts.update(_find_related_part(ctx, dp, RT_CHART))
                    image_parts.update(_find_related_part(ctx, dp, RT_IMAGE))
                sheet_info["charts"] = sorted(chart_parts)
                sheet_info["images"] = sorted(image_parts)

            sheets_out.append(sheet_info)

    chart_items = []
    for part in sorted(ctx.entries):
        if ctx.content_type_of(part) == CT_CHART or (part.startswith("xl/charts/") and part.endswith(".xml")):
            root = ctx.xml_roots.get(part)
            refs = [(f.text or "").strip() for f in root.iter(f"{{{C_NS}}}f") if (f.text or "").strip()] if root is not None else []
            chart_items.append({
                "part": part,
                "formulas": refs,
                "bar_charts": len(list(root.iter(f"{{{C_NS}}}barChart"))) if root is not None else 0,
            })

    return {
        "kind": "xlsx",
        "main_part": main_part,
        "sheets": sheets_out,
        "sheet_names": [s["name"] for s in sheets_out],
        "formulas": formulas_flat,
        "formula_texts": formula_texts,
        "shared_strings": list(sst),
        "drawings": sorted({p for s in sheets_out for p in s["drawings"]}),
        "charts": chart_items,
        "images": _image_entries(ctx),
    }


def _cell_ref_key(ref: str) -> tuple[int, int]:
    letters = "".join(ch for ch in ref if ch.isalpha())
    digits = "".join(ch for ch in ref if ch.isdigit())
    col = 0
    for ch in letters.upper():
        col = col * 26 + (ord(ch) - ord("A") + 1)
    return (int(digits) if digits.isdigit() else 0, col)


def _excel_date(raw: str):
    days = float(raw)
    epoch = datetime.date(1899, 12, 30)  # Excel 1900 date system (with Lotus leap-year offset)
    whole = int(days)
    frac = days - whole
    d = epoch + datetime.timedelta(days=whole)
    serial = int(days) if days.is_integer() else days
    if abs(frac) > 1e-9:
        seconds = round(frac * 86400)
        dt = datetime.datetime.combine(d, datetime.time()) + datetime.timedelta(seconds=seconds)
        return dt.isoformat(sep=" ", timespec="seconds"), serial
    return d.isoformat(), serial


def _word_summary(ctx: _Context) -> dict:
    main_part = ctx.main_part or ""
    doc = ctx.xml_roots.get(main_part)
    paragraphs: list[str] = []
    all_paragraphs: list[str] = []
    styles: list[str | None] = []
    headings: list[str] = []
    tables: list[list[list[str]]] = []
    bold_runs: list[str] = []
    italic_runs: list[str] = []
    page_breaks = 0
    hyperlinks: list[dict] = []
    math: list[str] = []
    math_fractions = 0
    headers: dict[str, list[str]] = {}
    footers: dict[str, list[str]] = {}

    if doc is not None and doc.tag == f"{{{W_NS}}}document":
        body = doc.find(f"{{{W_NS}}}body")
        if body is not None:
            top_ps = body.findall(W_P)
            paragraphs = [_w_p_text(p) for p in top_ps]
            styles = []
            for p in top_ps:
                ps = p.find(f"{{{W_NS}}}pPr/{{{W_NS}}}pStyle")
                val = ps.get(f"{{{W_NS}}}val") if ps is not None else None
                styles.append(val)
                if val and val.lower().startswith("heading"):
                    headings.append(_w_p_text(p))
            all_paragraphs = [_w_p_text(p) for p in body.iter(W_P)]
            for tbl in body.iter(W_TBL):
                rows_out = []
                for tr in tbl.findall(W_TR):
                    row_cells = []
                    for tc in tr.findall(W_TC):
                        ptexts = [_w_p_text(p) for p in tc.findall(W_P)]
                        row_cells.append("\n".join(ptexts))
                    rows_out.append(row_cells)
                tables.append(rows_out)

            for r in body.iter(W_R):
                rpr = r.find(f"{{{W_NS}}}rPr")
                rtext = "".join(t.text or "" for t in r.iter(W_T))
                if rtext:
                    if _is_on(rpr, "b"):
                        bold_runs.append(rtext)
                    if _is_on(rpr, "i"):
                        italic_runs.append(rtext)
            page_breaks = sum(
                1 for br in body.iter(f"{{{W_NS}}}br")
                if br.get(f"{{{W_NS}}}type") == "page"
            )
            for hl in body.iter(f"{{{W_NS}}}hyperlink"):
                rid = hl.get(f"{{{R_NS}}}id")
                rel = ctx.rel_for_rid(main_part, rid) if rid else None
                hyperlinks.append({
                    "rid": rid,
                    "text": _w_p_text(hl),
                    "target": (rel["target"] if rel else None),
                    "resolved": (rel["resolved"] if rel else None),
                    "external": bool(rel and rel["external"]),
                })

        for om in doc.iter(f"{{{M_NS}}}oMath"):
            math.append("".join(t.text or "" for t in om.iter(f"{{{M_NS}}}t")))
        math_fractions = len(list(doc.iter(f"{{{M_NS}}}f")))

        for target in sorted(_find_related_part(ctx, main_part, RT_HEADER)):
            r = ctx.xml_roots.get(target)
            headers[target] = [_w_p_text(p) for p in r.iter(W_P)] if r is not None else []
        for target in sorted(_find_related_part(ctx, main_part, RT_FOOTER)):
            r = ctx.xml_roots.get(target)
            footers[target] = [_w_p_text(p) for p in r.iter(W_P)] if r is not None else []

    header_texts = [t for part in sorted(headers) for t in headers[part]]
    footer_texts = [t for part in sorted(footers) for t in footers[part]]
    return {
        "kind": "docx",
        "main_part": main_part,
        "paragraphs": paragraphs,
        "non_empty_paragraphs": [p for p in paragraphs if p != ""],
        "all_paragraphs": all_paragraphs,
        "paragraph_styles": styles,
        "headings": headings,
        "tables": tables,
        "bold_runs": bold_runs,
        "italic_runs": italic_runs,
        "page_breaks": page_breaks,
        "hyperlinks": hyperlinks,
        "headers": headers,
        "footers": footers,
        "header_texts": header_texts,
        "footer_texts": footer_texts,
        "math": math,
        "math_fractions": math_fractions,
        "formulas": math,
        "formula_texts": math,
        "images": _image_entries(ctx),
    }


def _slide_title_and_texts(slide_root: ET.Element) -> tuple[str, list[str], list[dict]]:
    title = ""
    texts: list[str] = []
    shapes: list[dict] = []
    tree = slide_root.find(f".//{{{P_NS}}}spTree")
    if tree is None:
        return title, texts, shapes
    for sp in tree.iter(P_SP):
        ph = sp.find(f"{{{P_NS}}}nvSpPr/{{{P_NS}}}nvPr/{{{P_NS}}}ph")
        ph_type = ph.get("type") if ph is not None else None
        paras = []
        txbody = sp.find(f"{{{P_NS}}}txBody")
        if txbody is not None:
            for ap in txbody.findall(f"{{{A_NS}}}p"):
                t = _a_p_text(ap)
                if t:
                    paras.append(t)
        joined = "\n".join(paras)
        cnv = sp.find(f"{{{P_NS}}}nvSpPr/{{{P_NS}}}cNvPr")
        xfrm = sp.find(f"{{{P_NS}}}spPr/{{{A_NS}}}xfrm")
        coords = {"x": None, "y": None, "cx": None, "cy": None}
        if xfrm is not None:
            off = xfrm.find(f"{{{A_NS}}}off")
            ext = xfrm.find(f"{{{A_NS}}}ext")
            if off is not None:
                coords["x"] = _int_or_none(off.get("x"))
                coords["y"] = _int_or_none(off.get("y"))
            if ext is not None:
                coords["cx"] = _int_or_none(ext.get("cx"))
                coords["cy"] = _int_or_none(ext.get("cy"))
        shape_rec = {
            "id": cnv.get("id") if cnv is not None else None,
            "name": cnv.get("name") if cnv is not None else "",
            "ph_type": ph_type,
            "text": joined,
            **coords,
        }
        shapes.append(shape_rec)
        if ph_type in ("title", "ctrTitle") and not title and joined:
            title = paras[0] if len(paras) == 1 else joined
        if joined:
            texts.extend(paras)
    return title, texts, shapes


def _int_or_none(val: str | None):
    try:
        return int(val) if val is not None else None
    except ValueError:
        return None


def _ppt_summary(ctx: _Context) -> dict:
    main_part = ctx.main_part or ""
    pres = ctx.xml_roots.get(main_part)
    slide_entries: list[tuple[str, ET.Element | None]] = []
    if pres is not None:
        for sld in pres.iter(f"{{{P_NS}}}sldId"):
            rid = (sld.get(f"{{{R_NS}}}id") or "").strip()
            rel = ctx.rel_for_rid(main_part, rid)
            target = rel["resolved"] if rel and not rel["external"] else None
            if target and target in ctx.xml_roots and ctx.xml_roots[target].tag == f"{{{P_NS}}}sld":
                slide_entries.append((target, ctx.xml_roots[target]))

    slides_out = []
    all_notes: list[str] = []
    for target, sroot in slide_entries:
        assert sroot is not None
        title, texts, shapes = _slide_title_and_texts(sroot)
        tables = []
        for tbl in sroot.iter(f"{{{A_NS}}}tbl"):
            rows = []
            for tr in tbl.findall(f"{{{A_NS}}}tr"):
                cells = []
                for tc in tr.findall(f"{{{A_NS}}}tc"):
                    txbody = tc.find(f"{{{A_NS}}}txBody")
                    ptexts = [_a_p_text(p) for p in txbody.findall(f"{{{A_NS}}}p")] if txbody is not None else []
                    cells.append("\n".join(ptexts))
                rows.append(cells)
            tables.append(rows)

        pictures = []
        blips = sroot.iter(f"{{{A_NS}}}blip")
        for blip in blips:
            rid = blip.get(f"{{{R_NS}}}embed") or blip.get(f"{{{R_NS}}}link")
            rel = ctx.rel_for_rid(target, rid) if rid else None
            if rel and not rel["external"] and rel["resolved"] in ctx.file_names:
                if rel["resolved"] not in pictures:
                    pictures.append(rel["resolved"])

        layouts = _find_related_part(ctx, target, RT_SLIDE_LAYOUT)
        notes_parts = _find_related_part(ctx, target, RT_NOTES_SLIDE)
        notes_texts: list[str] = []
        for npart in sorted(notes_parts):
            nroot = ctx.xml_roots.get(npart)
            if nroot is None:
                continue
            body_paras: list[str] = []
            all_paras: list[str] = []
            for sp in nroot.iter(P_SP):
                ph = sp.find(f"{{{P_NS}}}nvSpPr/{{{P_NS}}}nvPr/{{{P_NS}}}ph")
                ptype = ph.get("type") if ph is not None else None
                txbody = sp.find(f"{{{P_NS}}}txBody")
                if txbody is None:
                    continue
                for ap in txbody.findall(f"{{{A_NS}}}p"):
                    t = _a_p_text(ap)
                    if t:
                        all_paras.append(t)
                        if ptype == "body":
                            body_paras.append(t)
            notes_texts.extend(body_paras if body_paras else all_paras)

        tr_el = sroot.find(f"{{{P_NS}}}transition")
        transition_kind = None
        if tr_el is not None:
            transition_kind = "present"
            for child in list(tr_el):
                transition_kind = child.tag.rsplit("}", 1)[-1]
                break

        slide_rec = {
            "part": target,
            "title": title,
            "texts": texts,
            "text": "\n".join(texts),
            "shapes": shapes,
            "pictures": pictures,
            "tables": tables,
            "layout": layouts[0] if layouts else None,
            "notes": notes_texts,
            "transition": transition_kind,
            "has_transition": transition_kind is not None,
        }
        slides_out.append(slide_rec)
        all_notes.extend(notes_texts)

    masters = sorted(p for p in ctx.file_names if p.startswith("ppt/slideMasters/") and p.endswith(".xml"))
    layouts = sorted(p for p in ctx.file_names if p.startswith("ppt/slideLayouts/") and p.endswith(".xml"))
    themes = sorted(p for p in ctx.file_names if p.startswith("ppt/theme/") and p.endswith(".xml"))
    return {
        "kind": "pptx",
        "main_part": main_part,
        "slide_parts": [s["part"] for s in slides_out],
        "slides": slides_out,
        "titles": [s["title"] for s in slides_out],
        "slide_count": len(slides_out),
        "masters": masters,
        "layouts": layouts,
        "themes": themes,
        "notes": all_notes,
        "images": _image_entries(ctx),
    }


def _build_summary(ctx: _Context) -> dict:
    if ctx.kind == "docx":
        return _word_summary(ctx)
    if ctx.kind == "xlsx":
        return _excel_summary(ctx)
    if ctx.kind == "pptx":
        return _ppt_summary(ctx)
    return {"kind": ctx.kind, "main_part": ctx.main_part, "images": _image_entries(ctx)}


def validate(path, expected_type: str | None = None) -> dict:
    """Validate an OOXML file read-only and return a JSON-serializable dict.

    Never raises for file/format errors.  Returns keys including:
      ok, kind, source_sha256, zip_entries, zip_entry_count, errors, error_codes,
      warnings, external_relationships, summary, semantic_summary.
    ``errors`` is a list of {"code", "message", "part"} dictionaries with Chinese
    ``message`` text; ``error_codes`` is the sorted unique list of codes.
    """
    errors: list[dict] = []
    warnings: list[str] = []
    seen_errors: set[tuple] = set()

    result = {
        "ok": False,
        "kind": None,
        "source_sha256": None,
        "zip_entries": [],
        "zip_entry_count": 0,
        "errors": errors,
        "error_codes": [],
        "warnings": warnings,
        "external_relationships": [],
        "summary": {},
        "semantic_summary": {},
    }

    try:
        path_str = os.fspath(path) if path is not None else ""
    except TypeError:
        result["error_codes"] = ["bad_parameter"]
        errors.append({"code": "bad_parameter", "message": f"path 参数必须是路径字符串，收到 {type(path).__name__}"})
        return result

    def add_error(code: str, message: str, part: str | None = None) -> None:
        key = (code, message, part)
        if key not in seen_errors:
            seen_errors.add(key)
            item = {"code": code, "message": message}
            if part is not None:
                item["part"] = part
            errors.append(item)

    def add_warning(message: str) -> None:
        if message not in warnings:
            warnings.append(message)

    sha_before = None
    ctx = _Context()
    try:
        if not path_str:
            add_error("bad_parameter", "文件路径为空")
        elif not os.path.exists(path_str) or not os.path.isfile(path_str):
            add_error("not_file", f"路径不存在或不是普通文件: {path_str}", path_str)
            try:
                sha_before = _sha256_file(path_str) if os.path.exists(path_str) else None
            except OSError:
                sha_before = None
        else:
            ctx, sha_before = _collect(path_str, add_error, add_warning)
            if ctx.zip_opened:
                _check_content_types_and_main(ctx, expected_type, add_error)
                _check_dangling_rids(ctx, add_error)
                if ctx.kind == "xlsx":
                    _check_spreadsheet(ctx, add_error)
                elif ctx.kind == "pptx":
                    _check_presentation(ctx, add_error)
                result["summary"] = _build_summary(ctx)
                result["semantic_summary"] = result["summary"]
            result["zip_entries"] = list(ctx.entries)
            result["zip_entry_count"] = len(ctx.entries)
            result["external_relationships"] = list(ctx.external_rels)
    except Exception as exc:  # defensive: validate() contract never raises
        add_error("internal_error", f"校验过程内部异常: {type(exc).__name__}: {exc}")
        result["summary"] = {"kind": ctx.kind, "main_part": ctx.main_part}
        result["semantic_summary"] = result["summary"]

    # Verify source file bytes/hash have not changed across validation.
    if sha_before is not None and path_str:
        try:
            sha_after = _sha256_file(path_str)
            result["source_sha256"] = sha_before
            data_sha = ctx.data_sha256
            read_sha_after = ctx.source_sha_after_read
            if sha_before != sha_after or (read_sha_after is not None and sha_before != read_sha_after) or (data_sha is not None and sha_before != data_sha):
                add_error("source_modified", f"校验期间源文件 SHA-256 发生变化: 前={sha_before} 后={sha_after}", path_str)
        except OSError as exc:
            add_error("source_modified", f"校验结束后无法重新计算源文件 SHA-256: {exc}", path_str)
    elif path_str and os.path.isfile(path_str):
        result["source_sha256"] = sha_before

    result["kind"] = ctx.kind
    errors.sort(key=lambda e: (e.get("code", ""), e.get("part", "") or "", e.get("message", "")))
    result["error_codes"] = sorted({e["code"] for e in errors})
    result["ok"] = not errors
    return result


def extract_summary(path) -> dict:
    """Extract a normalized semantic summary for round-trip comparison.

    Uses relationship graphs (not filename conventions or ZIP entry order) for
    document/sheet/slide/media linkage.  Safe against ZIP timestamp, compression
    level, entry order and XML indentation/declaration changes.  For structural
    pass/fail and error diagnostics call ``validate(path)`` separately.
    """
    return validate(path)["semantic_summary"]


def _cli(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="只读校验自建 OOXML 文档结构（ZIP、Content_Types、OPC 关系、XML 与语义摘要）",
    )
    parser.add_argument("file", help="待校验的 .docx/.xlsx/.pptx 文件")
    parser.add_argument("--expect-type", choices=["docx", "xlsx", "pptx"], default=None,
                        help="期望主部件类型（不匹配报 wrong_content_type，退出码 1）")
    parser.add_argument("--expect-kind", default=None,
                        help="期望类别别名：docx/xlsx/pptx、word/excel/powerpoint 或 W0-W4/E0-E4/P0-P4（用于映射期望类型）")
    parser.add_argument("--json", action="store_true", help="输出 JSON 结构化结果")
    args = parser.parse_args(argv)

    expected_type = args.expect_type
    if args.expect_kind is not None:
        k = args.expect_kind.strip().lower()
        alias_map = {
            "docx": "docx", "word": "docx",
            "xlsx": "xlsx", "excel": "xlsx",
            "pptx": "pptx", "ppt": "pptx", "powerpoint": "pptx",
        }
        mapped = alias_map.get(k)
        if mapped is None and len(k) == 2 and k[0] in ("w", "e", "p") and k[1] in "01234":
            mapped = {"w": "docx", "e": "xlsx", "p": "pptx"}[k[0]]
        if mapped is None:
            parser.error(f"--expect-kind 非法值: {args.expect_kind!r}")
        if expected_type is not None and expected_type != mapped:
            parser.error(f"--expect-type ({expected_type}) 与 --expect-kind ({mapped}) 冲突")
        expected_type = mapped

    res = validate(args.file, expected_type=expected_type)
    if args.json:
        print(json.dumps(res, ensure_ascii=False, sort_keys=True))
    else:
        print(f"校验结果：{'通过' if res['ok'] else '失败'}")
        print(f"文档类型：{res['kind'] or '未知'}")
        print(f"源文件 SHA-256：{res['source_sha256']}")
        print(f"ZIP 非目录条目数：{res['zip_entry_count']}")
        summary = res.get("summary") or {}
        if res["kind"] == "docx":
            print(f"正文顶层段落数：{len(summary.get('paragraphs', []))}，表格数：{len(summary.get('tables', []))}，图片数：{len(summary.get('images', []))}")
        elif res["kind"] == "xlsx":
            print(f"工作表数：{len(summary.get('sheets', []))}，公式数：{len(summary.get('formulas', []))}，图片数：{len(summary.get('images', []))}")
        elif res["kind"] == "pptx":
            print(f"幻灯片数（按关系顺序）：{len(summary.get('slides', []))}，图片数：{len(summary.get('images', []))}")
        if res["errors"]:
            print(f"错误（{len(res['errors'])}）：")
            for err in res["errors"]:
                loc = f" [{err['part']}]" if err.get("part") else ""
                print(f"  - {err['code']}{loc}：{err['message']}")
        if res["warnings"]:
            print(f"警告（{len(res['warnings'])}）：")
            for w in res["warnings"]:
                print(f"  - {w}")
    return 0 if res["ok"] else 1


if __name__ == "__main__":
    sys.exit(_cli())
