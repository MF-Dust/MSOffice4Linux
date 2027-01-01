#!/usr/bin/env python3
"""Self-contained unittest suite for ooxml_gen.py and ooxml_check.py.

Uses only the Python standard library and temporary directories.  Does not
access Office installations, Darling, dprefix-*, the network, or build outputs.
Run: python3 -B tests/test_ooxml_check.py -v
"""

from __future__ import annotations

import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile
import unittest
import urllib.parse
import xml.etree.ElementTree as ET
import zipfile
import zlib

REPO_ROOT = Path(__file__).resolve().parents[1]
GEN_PATH = REPO_ROOT / "tests" / "compat" / "ooxml_gen.py"
CHECK_PATH = REPO_ROOT / "tools" / "ooxml_check.py"
XML_DECL = b'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
FIXED_DATE = (2020, 1, 1, 0, 0, 0)


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


gen = _load_module("ooxml_gen_under_test", GEN_PATH)
chk = _load_module("ooxml_check_under_test", CHECK_PATH)

POSITIVE_KEYS = ["W0", "W1", "W2", "W3", "W4", "E0", "E1", "E2", "E3", "P0", "P1", "P2", "P3"]
EXPECTED_KIND = {
    "W": "docx", "E": "xlsx", "P": "pptx",
}
REL_NS = chk.REL_NS
CT_NS = chk.CT_NS


def sha256_file(path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(65536), b""):
            h.update(block)
    return h.hexdigest()


def zip_parts(data) -> dict[str, bytes]:
    raw = Path(data).read_bytes() if isinstance(data, (str, os.PathLike)) else data
    with zipfile.ZipFile(io.BytesIO(raw), "r") as zf:
        return {i.filename: zf.read(i) for i in zf.infolist() if not i.is_dir()}


def repack(parts: dict[str, bytes], compress_type=zipfile.ZIP_DEFLATED,
           compresslevel=None, date_time=FIXED_DATE, order=None) -> bytes:
    buf = io.BytesIO()
    kwargs = {} if compresslevel is None else {"compresslevel": compresslevel}
    with zipfile.ZipFile(buf, "w", **kwargs) as zf:
        names = list(order) if order is not None else list(parts.keys())
        for name in names:
            if name not in parts:
                continue
            info = zipfile.ZipInfo(name, date_time=date_time)
            info.compress_type = compress_type
            zf.writestr(info, parts[name])
    return buf.getvalue()


def mutate_zip_bytes(data: bytes, replacements: dict[str, bytes | None] | None = None,
                     additions: dict[str, bytes] | None = None,
                     remove: set[str] | None = None) -> bytes:
    parts = zip_parts(data)
    for name in (remove or set()):
        parts.pop(name, None)
    for name, val in (replacements or {}).items():
        if val is None:
            parts.pop(name, None)
        else:
            parts[name] = val
    for name, val in (additions or {}).items():
        parts[name] = val
    return repack(parts)


def xml_roundtrip(zip_bytes: bytes, part_name: str, mutate) -> bytes:
    part_xml = zip_parts(zip_bytes)[part_name]
    root = ET.fromstring(part_xml)
    mutate(root)
    new_xml = XML_DECL + ET.tostring(root, encoding="utf-8", xml_declaration=False)
    return mutate_zip_bytes(zip_bytes, {part_name: new_xml})


def decode_png_check(png: bytes) -> tuple[int, int, bytes]:
    """Parse PNG chunks, verify all CRCs, inflate IDAT and return (w, h, raw)."""
    assert png.startswith(b"\x89PNG\r\n\x1a\n"), "bad PNG signature"
    pos = 8
    idat = bytearray()
    w = h = 0
    saw_iend = False
    while pos < len(png):
        length = struct.unpack_from(">I", png, pos)[0]
        kind = png[pos + 4:pos + 8]
        payload = png[pos + 8:pos + 8 + length]
        crc = struct.unpack_from(">I", png, pos + 8 + length)[0]
        assert crc == (zlib.crc32(kind + payload) & 0xFFFFFFFF), f"bad CRC for {kind}"
        if kind == b"IHDR":
            w, h, depth, color_type, comp, filt, interlace = struct.unpack(">IIBBBBB", payload)
            assert (depth, color_type, comp, filt, interlace) == (8, 2, 0, 0, 0)
        elif kind == b"IDAT":
            idat.extend(payload)
        elif kind == b"IEND":
            saw_iend = True
        pos += 12 + length
    assert saw_iend and pos == len(png)
    raw = zlib.decompress(bytes(idat))
    assert len(raw) == h * (1 + 3 * w), "unexpected RGB scanline length"
    assert all(raw[y * (1 + 3 * w)] == 0 for y in range(h)), "unexpected filter byte"
    return w, h, raw


class OoxmlFixtureTests(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="ooxml-test-")
        self.addCleanup(self._tmp.cleanup)
        self.tmp = Path(self._tmp.name)
        self.out = self.tmp / "fixtures"
        self.paths = gen.generate_all(self.out)
        self.expected_positive = set(POSITIVE_KEYS)

    def _assert_ok(self, path, expected_type=None) -> dict:
        res = chk.validate(path, expected_type=expected_type)
        self.assertTrue(res["ok"], f"{path} unexpectedly failed: {res['errors']}")
        self.assertEqual(res["errors"], [])
        self.assertEqual(res["warnings"], [])
        self.assertEqual(res["summary"], res["semantic_summary"])
        json.dumps(res, ensure_ascii=False)  # must be JSON serializable
        return res

    def test_positive_keys_and_validate_ok(self) -> None:
        self.assertEqual(self.expected_positive.issubset(set(self.paths)), True)
        self.assertFalse(any(k in self.paths for k in ("E4", "P4")), "bare E4/P4 must not mix negatives into positives")
        for key in sorted(self.expected_positive):
            with self.subTest(case=key):
                kind = EXPECTED_KIND[key[0]]
                res = self._assert_ok(self.paths[key], expected_type=kind)
                self.assertEqual(res["kind"], kind)
                self.assertTrue(os.path.isabs(self.paths[key]))
                self.assertGreater(res["zip_entry_count"], 0)

    def test_word_w1_w2_w3_w4_semantics_and_png(self) -> None:
        s1 = chk.extract_summary(self.paths["W1"])
        self.assertGreaterEqual(len(s1["paragraphs"]), 3)
        joined1 = "\n".join(s1["paragraphs"])
        self.assertIn("UNIQUE-W1-中文-0001", joined1)
        self.assertIn("，", joined1)
        self.assertEqual(len({p for p in s1["paragraphs"] if p}), len([p for p in s1["paragraphs"] if p]))

        custom_path = self.tmp / "custom-marker.docx"
        custom_path.write_bytes(gen.build_docx("W1", marker="CUSTOM-标记-7788"))
        self._assert_ok(custom_path)
        s1c = chk.extract_summary(custom_path)
        self.assertTrue(all("CUSTOM-标记-7788" in p for p in s1c["paragraphs"]))
        self.assertEqual(len(set(s1c["paragraphs"])), len(s1c["paragraphs"]))

        s2 = chk.extract_summary(self.paths["W2"])
        self.assertIn("Heading1", s2["paragraph_styles"])
        self.assertIn("W2 标题 Heading1", s2["headings"])
        self.assertTrue(any("加粗" in t for t in s2["bold_runs"]))
        self.assertTrue(any("斜体" in t for t in s2["italic_runs"]))
        self.assertTrue(s2["tables"])
        self.assertGreaterEqual(len(s2["tables"][0]), 2)
        self.assertGreaterEqual(len(s2["tables"][0][0]), 2)
        self.assertIn("12", [c for row in s2["tables"][0] for c in row])
        self.assertIn("中文乙", [c for row in s2["tables"][0] for c in row])
        self.assertGreaterEqual(s2["page_breaks"], 1)

        s3 = chk.extract_summary(self.paths["W3"])
        imgs = {i["part"]: i for i in s3["images"]}
        self.assertIn("word/media/image1.png", imgs)
        with zipfile.ZipFile(self.paths["W3"]) as zf:
            png_bytes = zf.read("word/media/image1.png")
        self.assertEqual(imgs["word/media/image1.png"]["sha256"], hashlib.sha256(png_bytes).hexdigest())
        w, h, _raw = decode_png_check(png_bytes)
        self.assertEqual((w, h), (4, 3))
        self.assertEqual((imgs["word/media/image1.png"].get("width"), imgs["word/media/image1.png"].get("height")), (4, 3))

        self.assertTrue(any("W3 Header" in t for t in s3["header_texts"]))
        self.assertTrue(any("W3 Footer" in t for t in s3["footer_texts"]))
        self.assertTrue(s3["math"], "W3 OMML formula text missing")
        self.assertGreaterEqual(s3["math_fractions"], 1)
        self.assertTrue(s3["formulas"])
        ext_targets = [h["target"] for h in s3["hyperlinks"] if h["external"]]
        self.assertIn("https://example.invalid/", ext_targets)

        w4_path = Path(self.paths["W4"])
        self.assertTrue(w4_path.is_file())
        self.assertIn("长 路径", str(w4_path))
        self.assertGreater(len(str(w4_path)), 260)
        self.assertLess(len("长 文件名 中文"), 255)
        before = sha256_file(w4_path)
        res4 = self._assert_ok(w4_path, expected_type="docx")
        self.assertEqual(res4["source_sha256"], before)
        self.assertEqual(sha256_file(w4_path), before)

    def test_excel_e0_e1_e2_e3_semantics_and_recalc_cache(self) -> None:
        s0 = chk.extract_summary(self.paths["E0"])
        self.assertEqual(len(s0["sheets"]), 1)
        self.assertEqual(s0["sheets"][0]["cells"], {})

        s1 = chk.extract_summary(self.paths["E1"])
        cells = s1["sheets"][0]["cells"]
        self.assertEqual(cells["A1"]["type"], "number")
        self.assertEqual(cells["A1"]["value"], 42)
        self.assertEqual(cells["A2"]["type"], "number")
        self.assertAlmostEqual(cells["A2"]["value"], 3.1415)
        self.assertEqual(cells["B1"]["type"], "text")
        self.assertEqual(cells["B1"]["value"], "中文文本")
        self.assertEqual(cells["B2"]["value"], "含中文标点，测试！")
        self.assertEqual(cells["C1"]["type"], "date")
        self.assertEqual(cells["C1"]["numFmtId"], 14)
        self.assertEqual(cells["C1"]["value"], "2024-01-01")
        self.assertEqual(cells["C1"]["date_serial"], 45292)
        self.assertEqual(cells["C2"]["type"], "currency")
        self.assertEqual(cells["C2"]["value"], 1234.5)
        self.assertEqual(cells["C2"]["numFmt"], "¥#,##0.00")
        self.assertEqual(cells["D1"]["type"], "blank")
        self.assertIsNone(cells["D1"]["value"])
        self.assertNotIn("D2", cells)  # omitted cell is absent from coordinate map

        s2 = chk.extract_summary(self.paths["E2"])
        self.assertEqual(len(s2["sheets"]), 2)
        self.assertEqual(s2["sheet_names"], ["数据", "汇总"])
        data_sheet, summary_sheet = s2["sheets"]
        b1 = data_sheet["cells"]["B1"]
        ref_a1 = summary_sheet["cells"]["A1"]
        self.assertEqual(b1["formula"], "SUM(A1:A2)")
        self.assertEqual(b1["cached"], "5")
        self.assertEqual(ref_a1["formula"], "数据!B1")
        self.assertEqual(ref_a1["cached"], "5")
        self.assertIn("SUM(A1:A2)", s2["formula_texts"])
        self.assertIn("数据!B1", s2["formula_texts"])
        self.assertEqual(data_sheet["cells"]["C1"]["type"], "text")

        # Generator-provided post-edit version: A2=7 -> caches become 9, formulas unchanged.
        variant7 = self.tmp / "E2-a2-7.xlsx"
        variant7.write_bytes(gen.build_xlsx("E2", a2_value=7))
        self._assert_ok(variant7, expected_type="xlsx")
        sv7 = chk.extract_summary(variant7)
        self.assertEqual(sv7["sheets"][0]["cells"]["A2"]["value"], 7)
        self.assertEqual(sv7["sheets"][0]["cells"]["B1"]["cached"], "9")
        self.assertEqual(sv7["sheets"][1]["cells"]["A1"]["cached"], "9")
        self.assertEqual(sv7["sheets"][0]["cells"]["B1"]["formula"], "SUM(A1:A2)")
        self.assertEqual(sv7["sheets"][1]["cells"]["A1"]["formula"], "数据!B1")

        # Simulate editing A2=7 in XML while leaving old cached <v>5</v>: formula text stays <f>,
        # cached <v> stays separate and is never treated as a formula or recalculated by validator.
        e2_parts = zip_parts(self.paths["E2"])
        ns_s = gen.S_NS

        def bump_a2(root):
            for c in root.iter(f"{{{ns_s}}}c"):
                if c.get("r") == "A2":
                    c.find(f"{{{ns_s}}}v").text = "7"

        sheet1_path = data_sheet["part"]
        e2_parts[sheet1_path] = XML_DECL + ET.tostring(
            _mutate_root(e2_parts[sheet1_path], bump_a2), encoding="utf-8"
        )
        edited_path = self.tmp / "E2-A2-changed-stale-cache.xlsx"
        edited_path.write_bytes(repack(e2_parts))
        self._assert_ok(edited_path, expected_type="xlsx")
        se = chk.extract_summary(edited_path)
        self.assertEqual(se["sheets"][0]["cells"]["A2"]["value"], 7)
        self.assertEqual(se["sheets"][0]["cells"]["B1"]["formula"], "SUM(A1:A2)")
        self.assertEqual(se["sheets"][0]["cells"]["B1"]["cached"], "5")

        s3 = chk.extract_summary(self.paths["E3"])
        self.assertEqual(s3["sheet_names"], ["汇总", "Data"])
        sheet_main = s3["sheets"][0]
        self.assertIn("A1:C1", sheet_main["merges"])
        self.assertEqual(sheet_main["auto_filter"], "A3:C6")
        self.assertIsNotNone(sheet_main["freeze"])
        self.assertEqual(sheet_main["freeze"].get("xSplit"), "1")
        self.assertEqual(sheet_main["freeze"].get("ySplit"), "1")
        self.assertEqual(sheet_main["freeze"].get("state"), "frozen")
        self.assertTrue(sheet_main["drawings"])
        self.assertIn("xl/drawings/drawing1.xml", sheet_main["drawings"])
        self.assertIn("xl/charts/chart1.xml", sheet_main["charts"])
        self.assertTrue(sheet_main["images"])
        chart = [c for c in s3["charts"] if c["part"] == "xl/charts/chart1.xml"][0]
        self.assertGreaterEqual(chart["bar_charts"], 1)
        self.assertIn("Data!$B$2:$B$4", chart["formulas"])
        # Relationship chain worksheet -> drawing -> {image, chart} must be explicitly present.
        with zipfile.ZipFile(self.paths["E3"]) as zf:
            for rel_name in (
                "xl/worksheets/_rels/sheet1.xml.rels",
                "xl/drawings/_rels/drawing1.xml.rels",
            ):
                self.assertIn(rel_name, zf.namelist())

    def test_powerpoint_p0_p1_p2_p3_and_shape_move(self) -> None:
        s0 = chk.extract_summary(self.paths["P0"])
        self.assertEqual(s0["slide_count"], 1)
        self.assertEqual(s0["slides"][0]["title"], "")
        self.assertEqual(s0["slides"][0]["texts"], [])
        self.assertTrue(s0["masters"])
        self.assertTrue(s0["layouts"])
        self.assertTrue(s0["themes"])
        self.assertEqual(s0["slides"][0]["layout"], "ppt/slideLayouts/slideLayout1.xml")
        self.assertFalse(s0["slides"][0]["has_transition"])
        with zipfile.ZipFile(self.paths["P0"]) as zf:
            rels_root = ET.fromstring(zf.read("ppt/slides/_rels/slide1.xml.rels"))
            rel_types = [r.get("Type") for r in rels_root]
            self.assertIn(gen.RT_SLIDE_LAYOUT, rel_types)

        s1 = chk.extract_summary(self.paths["P1"])
        self.assertEqual(s1["titles"], ["第一页 标题 A", "Slide Two 标题 B", "第三页 中文 C"])
        self.assertEqual(len(set(s1["titles"])), 3)
        self.assertIn("English paragraph with 中文混排。", s1["slides"][0]["texts"])

        s2 = chk.extract_summary(self.paths["P2"])
        sl1 = s2["slides"][0]
        self.assertIn("ppt/media/image1.png", sl1["pictures"])
        self.assertEqual(len(sl1["tables"]), 1)
        self.assertIn("苹果", [c for row in sl1["tables"][0] for c in row])
        shape_a = [sh for sh in sl1["shapes"] if sh["name"] == "移动形状 A"]
        shape_b = [sh for sh in sl1["shapes"] if sh["name"] == "移动形状 B"]
        self.assertEqual(len(shape_a), 1)
        self.assertEqual(len(shape_b), 1)
        self.assertNotEqual((shape_a[0]["x"], shape_a[0]["y"]), (shape_b[0]["x"], shape_b[0]["y"]))
        self.assertTrue(any("Notes-Alpha-001" in n for n in sl1["notes"]))
        self.assertTrue(any("中文备注" in n for n in s2["notes"]))
        self.assertIn("ppt/theme/theme2.xml", s2["themes"])

        # Move shape A in a copy; extract_summary must report the new coordinates.
        def move_shape(root):
            for sp in root.iter(f"{{{chk.P_NS}}}sp"):
                cnv = sp.find(f"{{{chk.P_NS}}}nvSpPr/{{{chk.P_NS}}}cNvPr")
                if cnv is not None and cnv.get("name") == "移动形状 A":
                    off = sp.find(f"{{{chk.P_NS}}}spPr/{{{chk.A_NS}}}xfrm/{{{chk.A_NS}}}off")
                    off.set("x", "1111111")
                    off.set("y", "2222222")

        moved_bytes = xml_roundtrip(Path(self.paths["P2"]).read_bytes(), sl1["part"], move_shape)
        moved_path = self.tmp / "P2-moved.pptx"
        moved_path.write_bytes(moved_bytes)
        self._assert_ok(moved_path, expected_type="pptx")
        sm = chk.extract_summary(moved_path)
        moved_a = [sh for sh in sm["slides"][0]["shapes"] if sh["name"] == "移动形状 A"][0]
        self.assertEqual((moved_a["x"], moved_a["y"]), (1111111, 2222222))

        s3 = chk.extract_summary(self.paths["P3"])
        self.assertTrue(s3["slides"][0]["has_transition"])
        self.assertEqual(s3["slides"][0]["transition"], "fade")

    def test_generator_determinism_and_zip_metadata(self) -> None:
        out_a = self.tmp / "det-a" / "短"
        out_b = self.tmp / "deep" / "different-parent-name" / "det-b"
        ra = gen.generate_all(out_a)
        rb = gen.generate_all(out_b)
        self.assertEqual(set(ra), set(rb))
        for key in ra:
            self.assertEqual(sha256_file(ra[key]), sha256_file(rb[key]), f"non-deterministic {key}")

        with zipfile.ZipFile(self.paths["W3"]) as zf:
            infos = zf.infolist()
            self.assertEqual(len(infos), len({i.filename for i in infos}))
            for info in infos:
                self.assertEqual(info.date_time, FIXED_DATE)
                self.assertEqual(info.compress_type, zipfile.ZIP_DEFLATED)
                self.assertEqual(info.flag_bits & 0x1, 0)
                info.filename.encode("ascii")  # zip entry names stay simple ASCII

        self.assertEqual(gen.build_docx("W3"), gen.build_docx("W3"))
        self.assertEqual(gen.build_xlsx("E2"), gen.build_xlsx("E2"))
        self.assertEqual(gen.build_pptx("P2"), gen.build_pptx("P2"))

    def test_generate_all_case_filter_and_only_cli(self) -> None:
        sub_dir = self.tmp / "subset"
        res = gen.generate_all(sub_dir, cases=["W0", "E2"])
        self.assertEqual(set(res), {"W0", "E2"})
        self.assertTrue(all(Path(p).is_file() for p in res.values()))

        env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
        o1 = self.tmp / "cli-only-1"
        o2 = self.tmp / "cli-only-2"
        proc1 = subprocess.run(
            [sys.executable, "-B", str(GEN_PATH), str(o1), "--only", "W0,W1,E2,P3"],
            cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(proc1.returncode, 0, proc1.stderr)
        j1 = json.loads(proc1.stdout)
        self.assertEqual(set(j1), {"W0", "W1", "E2", "P3"})
        proc2 = subprocess.run(
            [sys.executable, "-B", str(GEN_PATH), str(o2), "--only", "W0,W1,E2,P3"],
            cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(proc2.returncode, 0, proc2.stderr)
        j2 = json.loads(proc2.stdout)
        for k in j1:
            self.assertEqual(sha256_file(j1[k]), sha256_file(j2[k]))

        bad = subprocess.run(
            [sys.executable, "-B", str(GEN_PATH), str(self.tmp / "bad"), "--only", "BOGUS"],
            cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(bad.returncode, 2)

    def test_checker_cli_json_exit_codes_and_expect_kind(self) -> None:
        env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
        base_cmd = [sys.executable, "-B", str(CHECK_PATH)]
        good = self.paths["W1"]
        p1 = subprocess.run(
            base_cmd + [good, "--json", "--expect-type", "docx"],
            cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(p1.returncode, 0, p1.stderr)
        j = json.loads(p1.stdout)
        for key in ("ok", "kind", "source_sha256", "zip_entries", "errors", "summary"):
            self.assertIn(key, j)
        self.assertTrue(j["ok"])

        p_text = subprocess.run(
            base_cmd + [good], cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(p_text.returncode, 0)
        self.assertIn("通过", p_text.stdout)

        p_wrong = subprocess.run(
            base_cmd + [good, "--expect-type", "xlsx", "--json"],
            cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(p_wrong.returncode, 1)
        jw = json.loads(p_wrong.stdout)
        self.assertFalse(jw["ok"])
        self.assertIn("wrong_content_type", jw["error_codes"])

        p_kind = subprocess.run(
            base_cmd + [self.paths["P1"], "--expect-kind", "P1", "--json"],
            cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(p_kind.returncode, 0, p_kind.stdout + p_kind.stderr)

        p_neg = subprocess.run(
            base_cmd + [self.paths["W4_corrupt_zip"], "--json"],
            cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(p_neg.returncode, 1)
        self.assertFalse(json.loads(p_neg.stdout)["ok"])

        for bad_args in (
            [],
            [good, "--expect-type", "pdf"],
            [good, "--expect-kind", "bogus"],
            [good, "--expect-type", "docx", "--expect-kind", "E1"],
        ):
            pb = subprocess.run(
                base_cmd + bad_args, cwd=str(self.tmp), env=env, stdin=subprocess.DEVNULL,
                capture_output=True, text=True, timeout=30,
            )
            self.assertEqual(pb.returncode, 2, f"expected exit 2 for {bad_args}")

    def test_generator_negative_cases_and_source_integrity(self) -> None:
        expected_codes = {
            "W4_corrupt_zip": {"not_zip"},
            "W4_missing_part": {"unresolved_target"},
            "W4_bad_xml": {"malformed_xml"},
            "W4_traversal_rel": {"unsafe_target"},
            "W4_missing_ct": {"missing_content_types"},
            "E4_corrupt_zip": {"not_zip"},
            "E4_bad_sheet_xml": {"malformed_xml"},
            "E4_traversal_rel": {"unsafe_target"},
            "P4_corrupt_zip": {"not_zip"},
            "P4_bad_slide_xml": {"malformed_xml"},
            "P4_missing_slide": {"missing_slide_part", "unresolved_target"},
        }
        for key, codes in expected_codes.items():
            with self.subTest(negative=key):
                path = self.paths[key]
                self.assertIn(f"{key.split('_')[0]}", os.path.basename(path))
                self.assertIn("negative", str(Path(path).parent))
                before = sha256_file(path)
                res = chk.validate(path)
                self.assertFalse(res["ok"], f"{key} should fail")
                self.assertTrue(codes.issubset(set(res["error_codes"])), f"{key}: got {res['error_codes']}, expected {codes}")
                self.assertEqual(sha256_file(path), before)
                self.assertEqual(res["source_sha256"], before)
                chk.extract_summary(path)  # must not raise on invalid inputs
                self.assertEqual(sha256_file(path), before)

    def test_zip_integrity_negatives_crc_duplicate_traversal_encrypted(self) -> None:
        missing = chk.validate(self.tmp / "does-not-exist.docx")
        self.assertFalse(missing["ok"])
        self.assertIn("not_file", missing["error_codes"])

        plain = self.tmp / "plain.docx"
        plain.write_bytes(b"This is not a zip archive at all.")
        self.assertIn("not_zip", chk.validate(plain)["error_codes"])

        # Bad CRC-32 via byte flip in a STORED entry.
        zbuf = io.BytesIO()
        with zipfile.ZipFile(zbuf, "w") as zf:
            zf.writestr("[Content_Types].xml", b"A" * 200, compress_type=zipfile.ZIP_STORED)
        raw = bytearray(zbuf.getvalue())
        fn_len, extra_len = struct.unpack_from("<HH", raw, 26)
        data_off = 30 + fn_len + extra_len
        raw[data_off + 10] ^= 0xFF
        bad_crc_path = self.tmp / "bad-crc.docx"
        bad_crc_path.write_bytes(bytes(raw))
        rc = chk.validate(bad_crc_path)
        self.assertFalse(rc["ok"])
        self.assertIn("bad_crc", rc["error_codes"])

        # Duplicate entry names.
        buf = io.BytesIO()
        import warnings
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            with zipfile.ZipFile(buf, "w") as zf:
                zf.writestr("dup.xml", b"<a/>")
                zf.writestr("dup.xml", b"<a/>")
        dup_path = self.tmp / "dup.docx"
        dup_path.write_bytes(buf.getvalue())
        self.assertIn("duplicate_entry", chk.validate(dup_path)["error_codes"])

        for bad_name in ("../evil.xml", "/abs-entry.xml", "word/../../escape.xml"):
            unsafe_data = mutate_zip_bytes(Path(self.paths["W0"]).read_bytes(), additions={bad_name: b"<x/>"})
            up = self.tmp / "unsafe-entry.docx"
            up.write_bytes(unsafe_data)
            self.assertIn("unsafe_target", chk.validate(up)["error_codes"])

        # Simulate general-purpose encrypted bit (0x1) in both local and central headers.
        enc_data = bytearray(Path(self.paths["E0"]).read_bytes())
        with zipfile.ZipFile(io.BytesIO(bytes(enc_data)), "r") as zf:
            offsets = [i.header_offset for i in zf.infolist() if not i.is_dir()]
            start_dir = zf.start_dir
        local_off = offsets[0]
        local_flags = struct.unpack_from("<H", enc_data, local_off + 6)[0]
        struct.pack_into("<H", enc_data, local_off + 6, local_flags | 0x1)
        pos = start_dir
        patched_central = False
        while pos < len(enc_data) - 46 and enc_data[pos:pos + 4] == b"PK\x01\x02":
            fnl, exl, cml = struct.unpack_from("<HHH", enc_data, pos + 28)
            if not patched_central:
                cflags = struct.unpack_from("<H", enc_data, pos + 8)[0]
                struct.pack_into("<H", enc_data, pos + 8, cflags | 0x1)
                patched_central = True
            pos += 46 + fnl + exl + cml
        self.assertTrue(patched_central)
        enc_path = self.tmp / "encrypted-flag.xlsx"
        enc_path.write_bytes(bytes(enc_data))
        er = chk.validate(enc_path)
        self.assertFalse(er["ok"])
        self.assertIn("encrypted_entry", er["error_codes"])

    def test_content_types_and_main_part_negatives_and_nonstandard_main_path(self) -> None:
        w0 = Path(self.paths["W0"]).read_bytes()

        def write_temp(name: str, blob: bytes) -> Path:
            p = self.tmp / name
            p.write_bytes(blob)
            return p

        no_ct = mutate_zip_bytes(w0, remove={"[Content_Types].xml"})
        self.assertIn("missing_content_types", chk.validate(write_temp("noct.docx", no_ct))["error_codes"])

        bad_ct = mutate_zip_bytes(w0, replacements={"[Content_Types].xml": b"<Types><broken>"})
        bc_codes = chk.validate(write_temp("badct.docx", bad_ct))["error_codes"]
        self.assertIn("bad_content_types", bc_codes)
        self.assertIn("malformed_xml", bc_codes)

        wrong_ct = xml_roundtrip(w0, "[Content_Types].xml", _set_main_override_ct("application/xml"))
        self.assertIn("wrong_content_type", chk.validate(write_temp("wrongct.docx", wrong_ct))["error_codes"])

        no_root_rels = mutate_zip_bytes(w0, remove={"_rels/.rels"})
        self.assertIn("missing_root_rel", chk.validate(write_temp("norootrels.docx", no_root_rels))["error_codes"])

        missing_main = mutate_zip_bytes(w0, remove={"word/document.xml"})
        mm_codes = chk.validate(write_temp("missingmain.docx", missing_main))["error_codes"]
        self.assertIn("missing_main_part", mm_codes)
        self.assertIn("unresolved_target", mm_codes)

        # Main part renamed into nested subfolder; validator must resolve via _rels/.rels and
        # resolve styles.xml relative to new main part directory.
        parts = zip_parts(w0)
        parts["word/alt/main-renamed.xml"] = parts.pop("word/document.xml")
        parts["word/alt/_rels/main-renamed.xml.rels"] = parts.pop("word/_rels/document.xml.rels").replace(
            b'Target="styles.xml"', b'Target="../styles.xml"'
        )
        parts["_rels/.rels"] = parts["_rels/.rels"].replace(
            b'Target="word/document.xml"', b'Target="word/alt/main-renamed.xml"'
        )
        parts["[Content_Types].xml"] = parts["[Content_Types].xml"].replace(
            b'PartName="/word/document.xml"', b'PartName="/word/alt/main-renamed.xml"'
        )
        renamed_path = write_temp("renamed-main.docx", repack(parts))
        rr = self._assert_ok(renamed_path, expected_type="docx")
        self.assertEqual(rr["summary"]["main_part"], "word/alt/main-renamed.xml")

        # Wrong main root namespace.
        def replace_root_namespace(xml_bytes: bytes) -> bytes:
            return xml_bytes.replace(
                b"http://schemas.openxmlformats.org/wordprocessingml/2006/main",
                b"http://schemas.openxmlformats.org/spreadsheetml/2006/main",
                1,
            )
        wrong_ns_path = write_temp("wrongns.docx", mutate_zip_bytes(w0, {
            "word/document.xml": replace_root_namespace(zip_parts(w0)["word/document.xml"]),
        }))
        self.assertIn("bad_main_root", chk.validate(wrong_ns_path)["error_codes"])

    def test_relationship_negatives_xxe_and_relative_targets(self) -> None:
        w1 = Path(self.paths["W1"]).read_bytes()
        w3 = Path(self.paths["W3"]).read_bytes()

        def run_doc_mutation(name: str, blob: bytes) -> dict:
            p = self.tmp / name
            p.write_bytes(blob)
            return chk.validate(p)

        # Missing internal target file.
        def add_rel(xml_bytes: bytes, rid: str, rtype: str, target: str, mode=None) -> bytes:
            root = ET.fromstring(xml_bytes)
            attrs = {"Id": rid, "Type": rtype, "Target": target}
            if mode:
                attrs["TargetMode"] = mode
            ET.SubElement(root, f"{{{REL_NS}}}Relationship", attrs)
            return XML_DECL + ET.tostring(root, encoding="utf-8")

        wrels = zip_parts(w1)["word/_rels/document.xml.rels"]
        missing_rel = mutate_zip_bytes(w1, {
            "word/_rels/document.xml.rels": add_rel(wrels, "rIdNew", gen.RT_HYPERLINK, "missing-target.xml"),
        })
        self.assertIn("unresolved_target", run_doc_mutation("missingrel.docx", missing_rel)["error_codes"])

        # Various escape encodings and backslashes -> unsafe_target.
        for idx, bad_t in enumerate((
            "../../escape.xml", "..%2F..%2Fescape.xml", "%2e%2e/%2e%2e/escape.xml",
            "%252e%252e/%252e%252e/escape.xml", "..\\..\\escape.xml",
        )):
            blob = mutate_zip_bytes(w1, {
                "word/_rels/document.xml.rels": add_rel(wrels, f"rIdBad{idx}", gen.RT_HYPERLINK, bad_t),
            })
            self.assertIn("unsafe_target", run_doc_mutation(f"trav-{idx}.docx", blob)["error_codes"], bad_t)

        # Root rels "../../escape.xml" also escapes (base is package root).
        root_rels_b = zip_parts(w1)["_rels/.rels"]
        root_trav = mutate_zip_bytes(w1, {
            "_rels/.rels": add_rel(root_rels_b, "rIdRootEsc", gen.RT_HYPERLINK, "../../escape.xml"),
        })
        self.assertIn("unsafe_target", run_doc_mutation("root-trav.docx", root_trav)["error_codes"])

        # Valid relative target ../customXml/item1.xml from word/document.xml resolves to customXml/item1.xml.
        rel_ok = mutate_zip_bytes(w1, {
            "word/_rels/document.xml.rels": add_rel(
                wrels, "rIdCustomXml",
                "http://schemas.openxmlformats.org/officeDocument/2006/relationships/customXml",
                "../customXml/item1.xml",
            ),
        }, additions={
            "customXml/item1.xml": '<?xml version="1.0" encoding="UTF-8"?><root>自定义 XML 数据</root>'.encode("utf-8"),
            "customXml/itemProps1.xml": b'<?xml version="1.0" encoding="UTF-8"?><ds:itemID xmlns:ds="http://schemas.openxmlformats.org/officeDocument/2006/customXml">x</ds:itemID>',
        })
        # Add customXml rel target ../customXml/item1.xml relative to word/document.xml is customXml/item1.xml -> exists.
        ok_res = run_doc_mutation("customxml-rel.docx", rel_ok)
        self.assertTrue(ok_res["ok"], ok_res["errors"])

        # External file:// target rejected, https external hyperlink allowed without network access.
        file_ext = mutate_zip_bytes(w1, {
            "word/_rels/document.xml.rels": add_rel(wrels, "rIdFile", gen.RT_HYPERLINK, "file:///etc/passwd", "External"),
        })
        file_res = run_doc_mutation("file-ext.docx", file_ext)
        self.assertFalse(file_res["ok"])
        self.assertIn("unsafe_target", file_res["error_codes"])

        https_ext = mutate_zip_bytes(w1, {
            "word/_rels/document.xml.rels": add_rel(wrels, "rIdHttps", gen.RT_HYPERLINK, "https://example.invalid/a%20b?x=1", "External"),
        })
        https_res = run_doc_mutation("https-ext.docx", https_ext)
        self.assertTrue(https_res["ok"], https_res["errors"])
        self.assertTrue(any(r["target"] == "https://example.invalid/a%20b?x=1" for r in https_res["external_relationships"]))

        # Dangling r:id in document.xml.
        def add_dangling_hl(root):
            hl = ET.SubElement(root, f"{{{chk.W_NS}}}hyperlink", {f"{{{chk.R_NS}}}id": "rIdDoesNotExist"})
            r = ET.SubElement(hl, f"{{{chk.W_NS}}}r")
            ET.SubElement(r, f"{{{chk.W_NS}}}t").text = "悬空链接"

        dangling = xml_roundtrip(w1, "word/document.xml", add_dangling_hl)
        self.assertIn("unresolved_rid", run_doc_mutation("dangling-rid.docx", dangling)["error_codes"])

        # Dangling r:embed in slide picture blip.
        def corrupt_embed(root):
            for blip in root.iter(f"{{{chk.A_NS}}}blip"):
                blip.set(f"{{{chk.R_NS}}}embed", "rIdNoSuchImage")
                break

        dangling_embed = xml_roundtrip(Path(self.paths["P2"]).read_bytes(), "ppt/slides/slide1.xml", corrupt_embed)
        self.assertIn("unresolved_rid", run_doc_mutation("dangling-embed.pptx", dangling_embed)["error_codes"])

        # Duplicate relationship Id and empty Type.
        dup_id_xml = mutate_zip_bytes(w1, {
            "word/_rels/document.xml.rels": add_rel(wrels, "rId1", gen.RT_HYPERLINK, "https://example.invalid/", "External"),
        })
        self.assertIn("bad_relationships", run_doc_mutation("dup-rel-id.docx", dup_id_xml)["error_codes"])

        bad_rels_xml = mutate_zip_bytes(w1, {"word/_rels/document.xml.rels": b"<Relationships><Relationship>"})
        self.assertIn("bad_relationships", run_doc_mutation("bad-rels-xml.docx", bad_rels_xml)["error_codes"])

        # XXE / <!ENTITY declarations must be rejected without expanding local files.
        doc_xml = zip_parts(w1)["word/document.xml"]
        xxe = doc_xml.replace(
            b"?>\n", b'?>\n<!DOCTYPE document [<!ENTITY xxe SYSTEM "file:///etc/passwd">]>\n', 1,
        )
        xxe_res = run_doc_mutation("xxe.docx", mutate_zip_bytes(w1, {"word/document.xml": xxe}))
        self.assertFalse(xxe_res["ok"])
        self.assertIn("xml_entity_forbidden", xxe_res["error_codes"])
        self.assertNotIn("root:x:0:0:", json.dumps(xxe_res, ensure_ascii=False))

        internal_entity = doc_xml.replace(b"?>\n", b'?>\n<!DOCTYPE document [<!ENTITY foo "bar">]>\n', 1)
        self.assertIn("xml_entity_forbidden", run_doc_mutation("int-entity.docx", mutate_zip_bytes(w1, {
            "word/document.xml": internal_entity,
        }))["error_codes"])

        # w3 sanity to confirm fixture still passes after all negative mutations above.
        self._assert_ok(self.paths["W3"])

    def test_spreadsheet_formula_and_shared_string_negatives(self) -> None:
        e1_parts = zip_parts(Path(self.paths["E1"]).read_bytes())

        def write_run(name: str, parts: dict[str, bytes]) -> dict:
            p = self.tmp / name
            p.write_bytes(repack(parts))
            return chk.validate(p)

        for bad_v in ("999", "-1", "not-an-int"):
            def set_b1_v(root, val=bad_v):
                for c in root.iter(f"{{{chk.S_NS}}}c"):
                    if c.get("r") == "B1":
                        c.find(f"{{{chk.S_NS}}}v").text = val
            parts = dict(e1_parts)
            parts["xl/worksheets/sheet1.xml"] = XML_DECL + ET.tostring(_mutate_root(parts["xl/worksheets/sheet1.xml"], set_b1_v), encoding="utf-8")
            self.assertIn("invalid_shared_string_index", write_run(f"sst-{bad_v}.xlsx", parts)["error_codes"])

        # t="s" but no sharedStrings table.
        parts_no_sst = dict(e1_parts)
        parts_no_sst.pop("xl/sharedStrings.xml", None)
        self.assertIn("invalid_shared_string_index", write_run("no-sst.xlsx", parts_no_sst)["error_codes"])

        # Empty formula rejected; formula text vs cached value clearly separated.
        def empty_formula(root):
            for c in root.iter(f"{{{chk.S_NS}}}c"):
                if c.get("r") == "A1":
                    ET.SubElement(c, f"{{{chk.S_NS}}}f").text = "   "

        parts_ef = dict(e1_parts)
        parts_ef["xl/worksheets/sheet1.xml"] = XML_DECL + ET.tostring(_mutate_root(parts_ef["xl/worksheets/sheet1.xml"], empty_formula), encoding="utf-8")
        self.assertIn("empty_formula", write_run("empty-f.xlsx", parts_ef)["error_codes"])

        e2_parts = zip_parts(Path(self.paths["E2"]).read_bytes())
        def change_cache_only(root):
            for c in root.iter(f"{{{chk.S_NS}}}c"):
                if c.get("r") == "B1":
                    c.find(f"{{{chk.S_NS}}}v").text = "999"
        e2_mod = dict(e2_parts)
        e2_mod["xl/worksheets/sheet1.xml"] = XML_DECL + ET.tostring(_mutate_root(e2_mod["xl/worksheets/sheet1.xml"], change_cache_only), encoding="utf-8")
        p_cache = self.tmp / "cache-999.xlsx"
        p_cache.write_bytes(repack(e2_mod))
        r_cache = chk.validate(p_cache, expected_type="xlsx")
        self.assertTrue(r_cache["ok"], r_cache["errors"])
        b1 = r_cache["summary"]["sheets"][0]["cells"]["B1"]
        self.assertEqual(b1["formula"], "SUM(A1:A2)")
        self.assertEqual(b1["cached"], "999")

    def test_slide_order_by_relationship_not_filename(self) -> None:
        shuffled_path = self.tmp / "P1-shuffled.pptx"
        gen.generate_pptx_with_slide_order(shuffled_path, case="P1", slide_order_mode="shuffled")
        r = self._assert_ok(shuffled_path, expected_type="pptx")
        s = r["summary"]
        self.assertEqual(s["slide_parts"], ["ppt/slides/slide2.xml", "ppt/slides/slide3.xml", "ppt/slides/slide1.xml"])
        self.assertEqual(s["titles"], [gen.P1_TITLES[1], gen.P1_TITLES[2], gen.P1_TITLES[0]])
        self.assertNotEqual(s["titles"], gen.P1_TITLES)

        # Arbitrary permutation passed via Python API.
        custom_pptx = self.tmp / "P1-perm.pptx"
        custom_pptx.write_bytes(gen.build_presentation("P1", slide_order=[3, 1, 2]))
        self._assert_ok(custom_pptx, expected_type="pptx")
        sc = chk.extract_summary(custom_pptx)
        self.assertEqual(sc["slide_parts"], ["ppt/slides/slide3.xml", "ppt/slides/slide1.xml", "ppt/slides/slide2.xml"])
        self.assertEqual(sc["titles"], [gen.P1_TITLES[2], gen.P1_TITLES[0], gen.P1_TITLES[1]])

        # Reversing ZIP physical entry order must not change presentation slide order.
        raw_parts = zip_parts(shuffled_path.read_bytes())
        order = list(reversed(list(raw_parts.keys())))
        reordered_zip = self.tmp / "P1-shuffled-rezip.pptx"
        reordered_zip.write_bytes(repack(raw_parts, order=order))
        self._assert_ok(reordered_zip, expected_type="pptx")
        self.assertEqual(chk.extract_summary(reordered_zip)["slide_parts"], s["slide_parts"])

    def test_source_protection_for_every_generated_sample(self) -> None:
        self.assertGreaterEqual(len(self.paths), 24)
        for key, path in sorted(self.paths.items()):
            with self.subTest(case=key):
                before_sha = sha256_file(path)
                before_bytes = Path(path).read_bytes()
                v = chk.validate(path)
                self.assertEqual(v["source_sha256"], before_sha)
                self.assertNotIn("source_modified", v["error_codes"])
                s = chk.extract_summary(path)
                self.assertIsInstance(s, dict)
                self.assertEqual(sha256_file(path), before_sha)
                self.assertEqual(Path(path).read_bytes(), before_bytes)

    def test_semantic_summary_stability_rezip_and_xml_formatting(self) -> None:
        # Test all three families with rich fixtures (incl. images, hyperlinks, formulas, notes, tables).
        cases = [
            ("W3", "docx"), ("W2", "docx"), ("E2", "xlsx"), ("E3", "xlsx"), ("P2", "pptx"),
        ]
        rng = random.Random(20260101)
        for key, expected_type in cases:
            with self.subTest(case=key):
                src = self.paths[key]
                base_summary = chk.extract_summary(src)
                parts = zip_parts(Path(src).read_bytes())

                variants = [
                    repack(parts, compress_type=zipfile.ZIP_STORED),
                    repack(parts, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9, date_time=(1998, 3, 4, 5, 6, 8)),
                ]
                # Random entry order + whitespace-indented XML + extra whitespace in XML declaration.
                formatted_parts: dict[str, bytes] = {}
                for name, blob in parts.items():
                    if name == "[Content_Types].xml" or name.endswith(".xml") or name.endswith(".rels"):
                        root = ET.fromstring(blob)
                        ET.indent(root, space="  ")
                        formatted_parts[name] = (
                            b'<?xml  version="1.0"   encoding="UTF-8"  standalone="yes" ?>\n\n'
                            + ET.tostring(root, encoding="utf-8", xml_declaration=False)
                            + b"\n\n"
                        )
                    else:
                        formatted_parts[name] = blob
                names = list(formatted_parts.keys())
                rng.shuffle(names)
                variants.append(repack(formatted_parts, compress_type=zipfile.ZIP_DEFLATED, compresslevel=1,
                                      date_time=(2024, 7, 8, 9, 10, 11), order=names))

                for idx, blob in enumerate(variants):
                    p = self.tmp / f"rezip-{key}-{idx}{Path(src).suffix}"
                    p.write_bytes(blob)
                    self._assert_ok(p, expected_type=expected_type)
                    got = chk.extract_summary(p)
                    self.assertEqual(got, base_summary, f"semantic_summary changed after rezip variant {idx} for {key}")


def _mutate_root(xml_bytes: bytes, fn) -> ET.Element:
    root = ET.fromstring(xml_bytes)
    fn(root)
    return root


def _set_main_override_ct(new_ct: str):
    def fn(root):
        for child in list(root):
            if child.tag == f"{{{CT_NS}}}Override" and child.get("PartName") == "/word/document.xml":
                child.set("ContentType", new_ct)
    return fn


if __name__ == "__main__":
    unittest.main()
