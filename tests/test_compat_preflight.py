"""完全自包含的 compat_preflight.py 单元测试（纯标准库 unittest）。

不依赖真实 Office、logs/、reports/d5、编译器或 macho-run 运行器。
运行：python3 -B tests/test_compat_preflight.py
"""
import copy
import csv
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOL = REPO_ROOT / "tools" / "compat_preflight.py"
sys.path.insert(0, str(REPO_ROOT / "tools"))
import compat_preflight as cpf  # noqa: E402

STAGES = [
    "parse_id", "paths_budget", "dependency_graph", "map_relocate",
    "bind", "tables_tls", "metadata_runtime",
]
APPS = ("Word", "Excel", "PowerPoint")


def run_cli(args, cwd=None, env=None):
    return subprocess.run(
        [sys.executable, "-B", str(TOOL)] + [str(a) for a in args],
        stdin=subprocess.DEVNULL, capture_output=True, text=True,
        timeout=30, cwd=str(cwd) if cwd else None, env=env,
    )


def make_ok_evidence(**overrides):
    data = {
        "schema_version": 1,
        "evidence_kind": "当前解析实测",
        "app_version": "未知",
        "loader_version": "macho-run-D9",
        "mode": "preflight",
        "entry": "guest",
        "ok": True,
        "stopped_at": None,
        "stages_completed": list(STAGES[:6]),
        "unreached_stages": ["metadata_runtime"],
        "counts": {k: 0 for k in cpf.COUNT_KEYS},
        "images": [{
            "init_index": 0,
            "discover_index": 0,
            "path": "libs/libA.dylib",
            "install_name": "@loader_path/libA.dylib",
            "mapped_bytes": 8192,
            "initializers": 1,
            "terminators": 0,
            "tls_descriptors": 0,
            "tls_template_bytes": 0,
            "weak_exports": 0,
            "imports_strong_bound": 2,
            "imports_weak_null": 0,
        }],
        "unchecked": ["metadata_runtime", "guest_code_execution"],
        "legacy_d5_unknown_fields": ["app_version"],
    }
    data["counts"].update({
        "images_loaded": 1, "images_mapped": 1, "strong_edges": 1,
        "imports_strong_entries": 2, "imports_strong_bound": 2,
    })
    for k, v in overrides.items():
        data[k] = copy.deepcopy(v)
    return data


def make_failed_evidence(**overrides):
    s = {
        "stage": "bind",
        "code": "missing_import",
        "category": "missing_import",
        "message": "missing import: @loader_path/libA.dylib _foo",
        "image": "guest",
        "library": "@loader_path/libA.dylib",
        "symbol": "_foo",
        "ordinal": 1,
        "strength": "strong",
    }
    s.update(overrides.pop("stopped_fields", {}))
    data = make_ok_evidence(
        ok=False,
        stopped_at=s,
        stages_completed=list(STAGES[:4]),
        unreached_stages=list(STAGES[4:]),
        **overrides,
    )
    data["counts"]["imports_strong_bound"] = 1
    return data


class CliSchemaTests(unittest.TestCase):
    def setUp(self):
        self.td = tempfile.TemporaryDirectory()
        self.addCleanup(self.td.cleanup)
        self.dir = Path(self.td.name)

    def write_json(self, name, obj):
        p = self.dir / name
        p.write_text(json.dumps(obj, ensure_ascii=False), encoding="utf-8")
        return p

    def test_help_for_all_commands(self):
        for args in (["--help"], ["check-schema", "--help"], ["compare", "--help"],
                     ["from-d5", "--help"], ["delta", "--help"]):
            with self.subTest(args=args):
                p = run_cli(args, cwd=self.dir)
                self.assertEqual(p.returncode, 0, p.stderr)
                self.assertTrue(p.stdout.strip())

    def test_valid_schema_variants_pass(self):
        for kind in ("历史静态推断", "当前解析实测", "自建执行", "真实执行"):
            with self.subTest(kind=kind):
                p = run_cli(["check-schema", self.write_json("ok.json", make_ok_evidence(evidence_kind=kind))], cwd=self.dir)
                self.assertEqual(p.returncode, 0, p.stderr)
                self.assertIn("SCHEMA_OK", p.stdout)
        for mode in ("preflight", "self-built", "real-app"):
            with self.subTest(mode=mode):
                p = run_cli(["check-schema", self.write_json("m.json", make_ok_evidence(mode=mode))], cwd=self.dir)
                self.assertEqual(p.returncode, 0, p.stderr)
        # 正常系统 install_name（/usr/lib 或 /System/Library）不是宿主临时路径泄漏。
        d = make_failed_evidence()
        d["stopped_at"]["library"] = "/usr/lib/libSystem.B.dylib"
        d["stopped_at"]["message"] = "flags=0x218085 weak mask 0x800000"
        p = run_cli(["check-schema", self.write_json("mac.json", d)], cwd=self.dir)
        self.assertEqual(p.returncode, 0, p.stderr)

    def test_bad_json_or_missing_file_fails(self):
        bad = self.dir / "bad.json"
        bad.write_text("{not json", encoding="utf-8")
        for target in (bad, self.dir / "does-not-exist.json"):
            p = run_cli(["check-schema", target], cwd=self.dir)
            self.assertNotEqual(p.returncode, 0)
            self.assertNotIn("SCHEMA_OK", p.stdout)

    def test_missing_keys_and_schema_version(self):
        for key in ("counts", "stopped_at", "images", "unchecked", "legacy_d5_unknown_fields", "stages_completed", "mode"):
            with self.subTest(missing=key):
                d = make_ok_evidence()
                del d[key]
                p = run_cli(["check-schema", self.write_json("missing.json", d)], cwd=self.dir)
                self.assertNotEqual(p.returncode, 0)
        d = make_ok_evidence(schema_version=2)
        self.assertNotEqual(run_cli(["check-schema", self.write_json("v2.json", d)]).returncode, 0)

    def test_unknown_evidence_kind_and_mode_and_stage(self):
        self.assertNotEqual(run_cli(["check-schema", self.write_json("k.json", make_ok_evidence(evidence_kind="猜测"))]).returncode, 0)
        self.assertNotEqual(run_cli(["check-schema", self.write_json("m.json", make_ok_evidence(mode="run"))]).returncode, 0)
        self.assertNotEqual(run_cli(["check-schema", self.write_json("s.json", make_failed_evidence(stopped_fields={"stage": "bad_stage"}))]).returncode, 0)

    def test_counts_keys_and_types(self):
        for mut in ("extra", "missing", "neg", "bool"):
            d = make_ok_evidence()
            if mut == "extra":
                d["counts"]["extra_key"] = 1
            elif mut == "missing":
                del d["counts"]["tls_images"]
            elif mut == "neg":
                d["counts"]["images_loaded"] = -1
            else:
                d["counts"]["images_loaded"] = True
            with self.subTest(mut=mut):
                self.assertNotEqual(run_cli(["check-schema", self.write_json("c.json", d)]).returncode, 0)

    def test_ok_stopped_at_contradictions_and_types(self):
        self.assertNotEqual(run_cli(["check-schema", self.write_json("a.json", make_ok_evidence(stopped_at={"stage": "bind"}))]).returncode, 0)
        self.assertNotEqual(run_cli(["check-schema", self.write_json("b.json", make_ok_evidence(ok=False, stopped_at=None))]).returncode, 0)
        bad_ord = make_failed_evidence(stopped_fields={"ordinal": "1"})
        self.assertNotEqual(run_cli(["check-schema", self.write_json("c.json", bad_ord)]).returncode, 0)

    def test_path_leaks_rejected(self):
        for text in ("/tmp/preflight-xyz/guest", "/home/user/guest", "/Users/alice/guest", "/var/tmp/t123/x"):
            for where in ("message", "entry", "image_field", "unchecked"):
                d = make_failed_evidence(stopped_fields={"message": text}) if where == "message" else make_ok_evidence()
                if where == "entry":
                    d["entry"] = text
                elif where == "image_field":
                    d["images"][0]["install_name"] = text
                elif where == "unchecked":
                    d["unchecked"].append(text)
                with self.subTest(text=text, where=where):
                    p = run_cli(["check-schema", self.write_json("leak.json", d)], cwd=self.dir)
                    self.assertNotEqual(p.returncode, 0)

    def test_custom_tmpdir_leak_rejected(self):
        from unittest import mock
        custom = Path(self.dir) / "custom-tmp-root"
        custom.mkdir()
        # tempfile.gettempdir() 有进程内缓存且忽略不存在目录，直接 patch 缓存目录测试前缀收集逻辑。
        with mock.patch.object(tempfile, "tempdir", str(custom)):
            prefixes = cpf.forbidden_path_prefixes()
            self.assertIn(str(custom.resolve()) + "/", prefixes)
            d = make_ok_evidence(entry=str(custom.resolve()) + "/foo")
            errs = cpf.validate_schema(d)
            self.assertTrue(any("临时路径" in e or "路径" in e for e in errs), errs)

    def test_address_leaks_rejected(self):
        for text in ("ptr 0x7f4a3c2b1d00 here", "addr=0x00007f1234567890", "x 0x7f0011223344"):
            d = make_failed_evidence(stopped_fields={"message": text})
            p = run_cli(["check-schema", self.write_json("addr.json", d)], cwd=self.dir)
            self.assertNotEqual(p.returncode, 0, text)


class CompareTests(unittest.TestCase):
    def setUp(self):
        self.td = tempfile.TemporaryDirectory()
        self.addCleanup(self.td.cleanup)
        self.dir = Path(self.td.name)

    def dump(self, name, obj):
        p = self.dir / name
        p.write_text(json.dumps(obj, ensure_ascii=False), encoding="utf-8")
        return p

    def run_compare(self, old, new, extra=None):
        outp = self.dir / "cmp.json"
        args = ["compare", self.dump("old.json", old), self.dump("new.json", new), "--json-out", outp] + list(extra or [])
        p = run_cli(args, cwd=self.dir)
        self.assertEqual(p.returncode, 0, p.stderr)
        data = json.loads(p.stdout)
        self.assertEqual(json.loads(outp.read_text(encoding="utf-8")), data)
        return data

    def test_equivalent_and_set_fields(self):
        a = make_ok_evidence()
        b = copy.deepcopy(a)
        b["unchecked"] = list(reversed(b["unchecked"]))
        res = self.run_compare(a, b)
        self.assertTrue(res["equivalent"])
        self.assertFalse(res["evidence_kind_changed"])
        self.assertEqual(res["stopped_at_diff"], {})
        self.assertEqual(res["counts_diff"], {})
        self.assertEqual(res["image_diff"], {})

    def test_stages_order_meaningful(self):
        a = make_ok_evidence()
        b = make_ok_evidence(stages_completed=list(reversed(STAGES[:6])))
        res = self.run_compare(a, b)
        self.assertFalse(res["equivalent"])
        self.assertIn("stages_completed", res["stages_diff"])

    def test_path_normalization_with_absolute_temp_inputs(self):
        a = make_ok_evidence()
        a["images"][0]["path"] = "./libs//libA.dylib"
        b = make_ok_evidence()
        b["images"][0]["path"] = "libs/libA.dylib"
        res = self.run_compare(a, b)
        self.assertTrue(res["equivalent"], res["summary"])
        self.assertTrue(res["normalization_applied"])

        # 含 /tmp/ 绝对路径的旧/新证据用于 compare 时不因泄漏扫描拒绝（退出 0），而是规范化后比较。
        c = make_ok_evidence()
        c["images"][0]["path"] = "/tmp/run-one/chain/libA.dylib"
        d = make_ok_evidence()
        d["images"][0]["path"] = "/tmp/run-two/chain/libA.dylib"
        res2 = self.run_compare(c, d)
        self.assertTrue(res2["equivalent"], res2["summary"])
        self.assertTrue(res2["normalization_applied"])
        self.assertTrue(res2["normalization_notes"])

    def test_different_evidence_kind_forces_not_equivalent(self):
        a = make_failed_evidence(evidence_kind="历史静态推断")
        b = make_failed_evidence(evidence_kind="当前解析实测")
        res = self.run_compare(a, b)
        self.assertFalse(res["equivalent"])
        self.assertTrue(res["evidence_kind_changed"])
        self.assertIn("证据种类不同", res["summary"])
        self.assertIn("不能直接等同", res["summary"])

    def test_stopped_symbol_and_count_and_image_diff(self):
        a = make_failed_evidence(stopped_fields={"symbol": "_foo_old"})
        b = make_failed_evidence(stopped_fields={"symbol": "_foo_new"})
        b["counts"]["imports_strong_bound"] = 99
        b["images"][0]["imports_strong_bound"] = 99
        res = self.run_compare(a, b)
        self.assertFalse(res["equivalent"])
        self.assertEqual(res["stopped_at_diff"]["symbol"], {"old": "_foo_old", "new": "_foo_new"})
        self.assertIn("imports_strong_bound", res["counts_diff"])
        self.assertTrue(res["image_diff"]["changed"])
        self.assertIn("_foo_new", res["summary"])

    def test_invalid_compare_inputs_exit_2(self):
        bad_json = self.dir / "broken.json"
        bad_json.write_text("{", encoding="utf-8")
        good = self.dump("good.json", make_ok_evidence())
        for bad in (
            bad_json,
            self.dump("v9.json", {"schema_version": 9, "ok": True}),
            self.dump("nocounts.json", {"schema_version": 1, "evidence_kind": "当前解析实测", "ok": True}),
            self.dump("list.json", [1, 2, 3]),
        ):
            with self.subTest(file=bad.name):
                p = run_cli(["compare", bad, good], cwd=self.dir)
                self.assertEqual(p.returncode, 2, p.stderr)
        # 双方都非法也退出 2。
        p = run_cli(["compare", bad_json, bad_json], cwd=self.dir)
        self.assertEqual(p.returncode, 2)


class FromD5Tests(unittest.TestCase):
    def setUp(self):
        self.td = tempfile.TemporaryDirectory()
        self.addCleanup(self.td.cleanup)
        self.dir = Path(self.td.name)

    def run_from_d5(self, d5, extra):
        src = self.dir / "D5.json"
        src.write_text(json.dumps(d5, ensure_ascii=False), encoding="utf-8")
        out = self.dir / "evidence.json"
        p = run_cli(["from-d5", src] + extra + ["--out", out], cwd=self.dir)
        self.assertEqual(p.returncode, 0, p.stderr)
        data = json.loads(p.stdout)
        self.assertEqual(json.loads(out.read_text(encoding="utf-8")), data)
        chk = run_cli(["check-schema", out], cwd=self.dir)
        self.assertEqual(chk.returncode, 0, chk.stderr)
        self.assertIn("SCHEMA_OK", chk.stdout)
        return data

    def test_minimal_d5_unknowns_and_kind(self):
        d = self.run_from_d5({}, ["--app", "Word"])
        self.assertEqual(d["evidence_kind"], "历史静态推断")
        self.assertEqual(d["mode"], "static-history")
        self.assertEqual(d["loader_version"], "D4-static-baseline")
        self.assertEqual(d["app_version"], "未知")
        self.assertFalse(d["ok"])
        self.assertIsNotNone(d["stopped_at"])
        self.assertEqual(d["stopped_at"]["strength"], "unknown")
        self.assertIn("历史静态推断（D4 规则）：", d["stopped_at"]["message"])
        self.assertEqual(d["stages_completed"], [])
        self.assertEqual(d["unreached_stages"], STAGES)
        for item in ("当前加载器实测", "运行时导入绑定", "回调与行为语义", "counts_unavailable_in_d5"):
            self.assertIn(item, d["unchecked"])
        self.assertTrue(set(d["legacy_d5_unknown_fields"]))

    def test_realistic_synthetic_d5_weak_defines(self):
        d5 = {
            "schema": "compat_startup/1",
            "main": "Contents/MacOS/Microsoft Word",
            "version": "16.16.27",
            "images": [
                {"path": "Contents/MacOS/Microsoft Word", "issues": ["weak_defines", "terminators"],
                 "flags": "0x218085", "initializers": 10, "terminators": 1, "entryoff": 4096},
                {"path": "Contents/Frameworks/Foo.framework/Versions/A/Foo", "issues": ["tls"],
                 "flags": "0x8000a0", "initializers": 5, "terminators": 2, "entryoff": None},
            ],
        }
        d = self.run_from_d5(d5, ["--app", "Word"])
        self.assertEqual(d["app_version"], "16.16.27")
        self.assertEqual(d["entry"], "Microsoft Word")
        self.assertEqual(d["stopped_at"]["code"], "weak_defines")
        self.assertEqual(d["stopped_at"]["stage"], "parse_id")
        self.assertEqual(d["counts"]["initializer_slots"], 15)
        self.assertEqual(d["counts"]["terminator_slots"], 3)
        self.assertEqual(d["counts"]["tls_images"], 1)
        self.assertEqual(d["images"][1]["install_name"], "未知")
        self.assertEqual(d["images"][0]["path"], "Contents/MacOS/Microsoft Word")
        # --version 覆盖
        d2 = self.run_from_d5(d5, ["--app", "Word", "--version", "99.1"])
        self.assertEqual(d2["app_version"], "99.1")

    def test_d5_without_images_or_with_temp_main_path_still_valid(self):
        d = self.run_from_d5({"main": "/tmp/fake-build/Word", "images": []}, ["--app", "Excel"])
        self.assertEqual(d["entry"], "Word")
        self.assertEqual(d["app_version"], "未知")
        self.assertEqual(cpf.validate_schema(d), [])


class DeltaTests(unittest.TestCase):
    FIELDNAMES = (
        ["install_name", "D4_provided"]
        + [f"{app}_{suffix}" for app in APPS
           for suffix in ("load", "strong", "bound_strong", "missing_strong", "weak", "bound_weak")]
    )

    def setUp(self):
        self.td = tempfile.TemporaryDirectory()
        self.addCleanup(self.td.cleanup)
        self.dir = Path(self.td.name)

    @staticmethod
    def row(install_name, word_load="required", w_strong=0, w_bound=0, d4=0):
        r = {"install_name": install_name, "D4_provided": str(d4)}
        for app in APPS:
            r[f"{app}_load"] = word_load
            r[f"{app}_strong"] = str(w_strong)
            r[f"{app}_bound_strong"] = str(w_bound)
            r[f"{app}_missing_strong"] = str(w_strong - w_bound)
            r[f"{app}_weak"] = "0"
            r[f"{app}_bound_weak"] = "0"
        return r

    def write_tsv(self, path, rows):
        with open(path, "w", encoding="utf-8", newline="") as f:
            w = csv.DictWriter(f, fieldnames=self.FIELDNAMES, delimiter="\t")
            w.writeheader()
            for r in rows:
                w.writerow(r)

    def write_exports(self, path, pairs):
        Path(path).write_text("".join(f"{l}\t{s}\n" for l, s in pairs), encoding="utf-8")

    def build_48_fixture(self):
        lib_a = "/opt/vendorA/Foo.framework"
        lib_b = "/opt/vendorB/Foo.framework"  # 与 lib_a 末项 Foo.framework 完全相同！
        lib_c = "/usr/lib/libCovered.dylib"
        lib_weak = "/usr/lib/libWeakOnly.dylib"
        lib_zero = "/usr/lib/libZeroImport.dylib"
        lib_absent = "/usr/lib/libAbsent.dylib"
        lib_f1 = "/opt/f1/Common.dylib"
        lib_f2 = "/opt/f2/Common.dylib"  # 与 lib_f1 末项 Common.dylib 相同

        rows = [
            self.row(lib_a, "required", 2, 0),
            self.row(lib_b, "required", 2, 0),
            self.row(lib_c, "required", 2, 1, d4=1),
            self.row(lib_weak, "weak", 0, 0),
            self.row(lib_zero, "required", 0, 0),
            self.row(lib_absent, "-", 0, 0),
            self.row(lib_f1, "required", 1, 0),
            self.row(lib_f2, "required", 1, 0),
        ]
        for i in range(len(rows), 48):
            rows.append(self.row(f"/opt/synthetic/libFill{i:02d}.dylib", "required", 1, 0))

        # D5 JSON 逐符号列表（含 bound 标志：lib_c 的 _already 在 D4 已 bound）。
        strong_syms = {
            lib_a: {"_alpha": False, "_shared": False},
            lib_b: {"_alpha": False, "_beta": False},
            lib_c: {"_already": True, "_newly": False},
            lib_f1: {"_common_sym": False},
            lib_f2: {"_common_sym": False},
        }
        for i in range(8, 48):
            strong_syms[f"/opt/synthetic/libFill{i:02d}.dylib"] = {f"_fill_sym_{i}": False}

        json_dir = self.dir / "d5json"
        json_dir.mkdir()
        sys_imports = []
        for lib, syms in strong_syms.items():
            for sym, bound in syms.items():
                sys_imports.append({"library": lib, "symbol": sym, "weak": False, "bound": bound})
        # 弱符号行也要出现以确保不被误算进强导入。
        sys_imports.append({"library": lib_weak, "symbol": "_weak_sym", "weak": True, "bound": False})
        for app in APPS:
            (json_dir / f"{app}.json").write_text(json.dumps({
                "schema": "compat_startup/1", "version": "16.16.27", "system_imports": sys_imports,
            }, ensure_ascii=False), encoding="utf-8")

        before_pairs = [(lib_c, "_already")]  # 与 D5 bound=True 完全一致，交叉核对 mismatch=0
        after_pairs = [
            (lib_a, "_alpha"),   # 仅 vendorA 命中 _alpha；vendorB 也导入 _alpha 但未提供安装名
            (lib_a, "_beta"),   # vendorA 的 _beta 不在 lib_a D5 导入中，不应冒领给 vendorB
            (lib_c, "_already"), (lib_c, "_newly"),
            (lib_f1, "_common_sym"),  # 只给 f1 的完整路径，f2 不得因末项同名而冒领
        ]
        return {
            "lib_a": lib_a, "lib_b": lib_b, "lib_c": lib_c, "lib_weak": lib_weak,
            "lib_zero": lib_zero, "lib_absent": lib_absent, "lib_f1": lib_f1, "lib_f2": lib_f2,
            "rows": rows, "json_dir": json_dir, "before_pairs": before_pairs, "after_pairs": after_pairs,
        }

    def test_delta_48_full_install_name_matching(self):
        fx = self.build_48_fixture()
        tsv_path = self.dir / "D5.tsv"
        self.write_tsv(tsv_path, fx["rows"])
        before_exp = self.dir / "before.tsv"
        after_exp = self.dir / "after.tsv"
        self.write_exports(before_exp, fx["before_pairs"])
        self.write_exports(after_exp, fx["after_pairs"])
        md_out = self.dir / "out" / "D5-METADATA-DELTA.md"
        json_out = self.dir / "out" / "delta.json"

        p = run_cli([
            "delta", "--d5-tsv", tsv_path, "--d5-json-dir", fx["json_dir"],
            "--before-exports", before_exp, "--after-exports", after_exp,
            "--out-md", md_out, "--out-json", json_out,
        ], cwd=self.dir)
        self.assertEqual(p.returncode, 0, p.stderr)
        res = json.loads(p.stdout)
        self.assertEqual(json.loads(json_out.read_text(encoding="utf-8")), res)
        md = md_out.read_text(encoding="utf-8")
        self.assertEqual(res["evidence_kind"], "历史静态推断")
        self.assertIn("历史静态推断", md)
        self.assertIn("D5 阻塞表（按完整安装名去重）", md)
        self.assertIn("ID | 来源证据 | 强弱 | 首次失败点 | 影响应用 | 最小夹具 | 负责人 | 处理方案 | 通过条件 | 复现记录 | 残余风险", md)

        libs = res["libraries"]
        self.assertEqual(len(libs), 48)
        by_lib = {e["install_name"]: e for e in libs}
        self.assertEqual(len(by_lib), 48)

        # 1. vendorA 提供安装名并精确命中 _alpha（但缺 _shared）。
        a = by_lib[fx["lib_a"]]["apps"]["Word"]
        self.assertTrue(by_lib[fx["lib_a"]]["provided_now"])
        self.assertTrue(a["symbol_exact"])
        self.assertEqual((a["est_bound_strong"], a["est_missing_strong"]), (1, 1))
        self.assertEqual(a["newly_covered_count"], 1)
        self.assertEqual(a["status"], "强加载但提供绑定表仍缺符号")

        # 2. vendorB 与 vendorA 末项同为 Foo.framework，但安装名不同，绝不冒领。
        b = by_lib[fx["lib_b"]]["apps"]["Word"]
        self.assertFalse(by_lib[fx["lib_b"]]["provided_now"])
        self.assertEqual((b["est_bound_strong"], b["est_missing_strong"]), (0, 2))
        self.assertEqual(b["newly_covered_count"], 0)
        self.assertEqual(b["status"], "强导入待实现")

        # 3. 已覆盖库 lib_c 精确新增 _newly，状态为 已有绑定（行为验证见说明）。
        c = by_lib[fx["lib_c"]]["apps"]["Word"]
        self.assertEqual((c["est_bound_strong"], c["est_missing_strong"]), (2, 0))
        self.assertEqual(c["newly_covered_count"], 1)
        self.assertEqual(c["status"], "已有绑定（行为验证见说明）")

        # 4. 其余状态分类。
        self.assertEqual(by_lib[fx["lib_weak"]]["apps"]["Word"]["status"], "仅弱可选")
        self.assertEqual(by_lib[fx["lib_zero"]]["apps"]["Word"]["status"], "强加载无直接导入")
        self.assertEqual(by_lib[fx["lib_absent"]]["apps"]["Word"]["status"], "未涉及")

        # 5. 同名末项 Common.dylib 在 f2 不冒领 f1 的符号。
        f1 = by_lib[fx["lib_f1"]]["apps"]["Word"]
        f2 = by_lib[fx["lib_f2"]]["apps"]["Word"]
        self.assertEqual(f1["est_bound_strong"], 1)
        self.assertEqual(f2["est_bound_strong"], 0)
        self.assertFalse(by_lib[fx["lib_f2"]]["provided_now"])

        # 6. 新增符号 Top 列表中 vendorB 不得出现冒领命中。
        new_pairs = {(s["library"], s["symbol"]) for s in res["top_new_symbols"]}
        self.assertIn((fx["lib_a"], "_alpha"), new_pairs)
        self.assertNotIn((fx["lib_b"], "_alpha"), new_pairs)
        self.assertNotIn((fx["lib_b"], "_beta"), new_pairs)
        self.assertNotIn((fx["lib_f2"], "_common_sym"), new_pairs)

        # 7. 汇总计数与 D5 基线核对：lib_a 新增 1（_alpha）、lib_c 新增 1（_newly）、lib_f1 新增 1（_common_sym）= 3。
        s = res["app_summary"]["Word"]
        self.assertEqual(s["crosscheck_before_exports_vs_d5_bound_pairs_mismatch"], 0)
        self.assertEqual(s["newly_covered_strong_count"], 3)

    def test_delta_without_before_exports_or_json_uses_tsv_baseline(self):
        rows = [
            self.row("/usr/lib/libA.dylib", "required", 2, 1, d4=1),
            self.row("/usr/lib/libB.dylib", "weak", 0, 0),
            self.row("/usr/lib/libC.dylib", "-", 0, 0),
        ]
        tsv_path = self.dir / "small.tsv"
        self.write_tsv(tsv_path, rows)
        after_exp = self.dir / "after.tsv"
        self.write_exports(after_exp, [("/usr/lib/libA.dylib", "_sym_new")])
        md_out = self.dir / "out.md"

        p = run_cli(["delta", "--d5-tsv", tsv_path, "--after-exports", after_exp, "--out-md", md_out], cwd=self.dir)
        self.assertEqual(p.returncode, 0, p.stderr)
        res = json.loads(p.stdout)
        self.assertIsNone(res["inputs"]["before_exports"])
        md = md_out.read_text(encoding="utf-8")
        self.assertIn("D4 基线", md)
        self.assertIn("历史静态推断", md)
        self.assertIn("不是运行时绑定实测", md)
        by_lib = {e["install_name"]: e for e in res["libraries"]}
        a = by_lib["/usr/lib/libA.dylib"]["apps"]["Word"]
        self.assertFalse(a["symbol_exact"])
        self.assertIn("符号级未知，仅库级绑定可用", a["symbol_note"])
        self.assertEqual(a["est_bound_strong"], 1)  # 保守不冒领未知增量

    def test_delta_invalid_exports_tsv_fails(self):
        tsv_path = self.dir / "t.tsv"
        self.write_tsv(tsv_path, [self.row("/usr/lib/libA.dylib", "required", 1, 0)])
        bad_exp = self.dir / "bad.tsv"
        bad_exp.write_text("only-one-column\n", encoding="utf-8")
        p = run_cli(["delta", "--d5-tsv", tsv_path, "--after-exports", bad_exp, "--out-md", self.dir / "x.md"], cwd=self.dir)
        self.assertEqual(p.returncode, 2, p.stderr)


class PureFunctionUnitTests(unittest.TestCase):
    """补充直接函数级检查（不作为 subprocess 测试的替代，仅交叉覆盖边界）。"""

    def test_validate_schema_error_dedup(self):
        self.assertEqual(cpf.validate_schema(make_ok_evidence()), [])


if __name__ == "__main__":
    unittest.main(verbosity=2)
