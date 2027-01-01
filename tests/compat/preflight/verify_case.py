#!/usr/bin/env python3
"""Per-case assertion helper for tests/compat/preflight/run.sh (stdlib only)."""
import argparse
import filecmp
import json
from pathlib import Path
import posixpath
import subprocess
import sys

STAGES = [
    "parse_id", "paths_budget", "dependency_graph", "map_relocate",
    "bind", "tables_tls", "metadata_runtime",
]
FORBIDDEN_MARKERS = (
    "CTOR_SIDE_EFFECT", "MAIN_SIDE_EFFECT", "DTOR_SIDE_EFFECT", "NOEXEC_CTOR_SIDE_EFFECT",
)


def run_check_schema(root, path):
    proc = subprocess.run(
        [sys.executable, "-B", str(root / "tools/compat_preflight.py"), "check-schema", str(path)],
        stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=10,
    )
    return proc.returncode, proc.stdout.strip(), proc.stderr.strip()


def case_errors(name, data):
    errs = []
    ok_expected = name in {
        "chain_ok", "cycle_ok", "weak_missing_ok", "terminator_ok",
        "tls_valid", "noexec_fixture_preflight",
    }
    c = data.get("counts") if isinstance(data.get("counts"), dict) else {}
    s = data.get("stopped_at")
    completed = data.get("stages_completed")
    unreached = data.get("unreached_stages")

    if data.get("ok") is not ok_expected:
        errs.append(f"ok={data.get('ok')} 期望 {ok_expected}")

    if ok_expected:
        if s is not None:
            errs.append(f"正例 stopped_at 应为 null，实际 {s}")
        if completed != STAGES[:6]:
            errs.append(f"正例 stages_completed 应为前 6 阶段，实际 {completed}")
        if unreached != ["metadata_runtime"]:
            errs.append(f"正例 unreached_stages 应为 ['metadata_runtime']，实际 {unreached}")
    else:
        if not isinstance(s, dict):
            errs.append("反例 stopped_at 必须是对象")
            return errs
        st = s.get("stage")
        if st not in STAGES:
            errs.append(f"stopped_at.stage 非法: {st!r}")
        else:
            if not isinstance(completed, list) or st in completed:
                errs.append("stages_completed 不应包含失败阶段")
            if not isinstance(unreached, list) or st not in unreached:
                errs.append("unreached_stages 应包含 stopped_at.stage")
            if isinstance(completed, list) and isinstance(unreached, list):
                expected_completed = STAGES[:STAGES.index(st)]
                expected_unreached = STAGES[STAGES.index(st):]
                if completed != expected_completed:
                    errs.append(f"stages_completed 应为 {expected_completed}，实际 {completed}")
                if unreached != expected_unreached:
                    errs.append(f"unreached_stages 应为 {expected_unreached}，实际 {unreached}")

    if name == "chain_ok":
        if c.get("images_loaded") != 3 or c.get("images_mapped") != 3:
            errs.append(f"chain images_loaded/mapped 应为 3，实际 {c.get('images_loaded')}/{c.get('images_mapped')}")
        if c.get("strong_edges") != 3 or c.get("weak_edges") != 0:
            errs.append("chain strong_edges 应为 3、weak_edges 应为 0")
        if (c.get("imports_strong_bound") or 0) < 3:
            errs.append("chain imports_strong_bound 应 >= 3")
        imgs = data.get("images") or []
        basenames = sorted(posixpath.basename(im.get("path", "")) for im in imgs if isinstance(im, dict))
        if basenames != ["guest", "libA.dylib", "libB.dylib"]:
            errs.append(f"chain 映像集合不符: {basenames}")
        for im in imgs:
            p = im.get("path", "")
            if not p or p.startswith("/"):
                errs.append(f"image.path 应为相对路径: {p!r}")
    elif name == "cycle_ok":
        if c.get("images_loaded") != 3:
            errs.append(f"cycle images_loaded 应为 3，实际 {c.get('images_loaded')}")
        if (c.get("strong_edges") or 0) < 3:
            errs.append("cycle strong_edges 应 >= 3")
    elif name == "weak_missing_ok":
        if c.get("missing_weak_libraries") != 1 or c.get("weak_edges") != 1:
            errs.append(f"missing_weak_libraries/weak_edges 应为 1/1，实际 {c.get('missing_weak_libraries')}/{c.get('weak_edges')}")
        if (c.get("imports_weak_null") or 0) < 1:
            errs.append("缺失弱库导入应置 null（imports_weak_null >= 1）")
    elif name == "terminator_ok":
        if c.get("terminator_slots") != 1:
            errs.append(f"terminator_slots 应为 1，实际 {c.get('terminator_slots')}")
        if "terminator_behavior" not in (data.get("unchecked") or []):
            errs.append("unchecked 应包含 terminator_behavior")
    elif name == "noexec_fixture_preflight":
        if c.get("terminator_slots") != 1 or c.get("initializer_slots") != 1:
            errs.append("noexec_fixture 应各有 1 个初始化/终止槽")
    elif name == "tls_valid":
        if c.get("tls_images", 0) < 1 or c.get("tls_template_bytes", 0) <= 0 or c.get("tls_descriptors", 0) < 1:
            errs.append(f"tls_valid 计数不符: images={c.get('tls_images')} bytes={c.get('tls_template_bytes')} desc={c.get('tls_descriptors')}")
    elif name == "missing_strong_import":
        if s.get("stage") != "bind" or s.get("code") != "missing_import":
            errs.append(f"missing_import 期望 stage=bind code=missing_import，实际 {s.get('stage')}/{s.get('code')}")
        if s.get("strength") != "strong":
            errs.append(f"strength 应为 strong，实际 {s.get('strength')}")
        if s.get("symbol") != "_pf_missing_symbol":
            errs.append(f"symbol 应为 _pf_missing_symbol，实际 {s.get('symbol')}")
        if "tables_tls" not in (unreached or []) or "metadata_runtime" not in (unreached or []):
            errs.append("unreached_stages 必须含 tables_tls 和 metadata_runtime")
        if "map_relocate" not in (completed or []) or "bind" in (completed or []):
            errs.append("stages_completed 必须含 map_relocate 且不含 bind")
    elif name in ("invalid_init_table", "invalid_term_table"):
        if s.get("stage") != "tables_tls":
            errs.append(f"错误表应在 tables_tls 阶段失败，实际 {s.get('stage')}")
        if not s.get("code") or not s.get("category"):
            errs.append("错误表错误分类 code/category 必须非空")
    elif name in ("missing_library", "invalid_rpath"):
        if s.get("stage") != "paths_budget":
            errs.append(f"非法路径/缺库应在 paths_budget 失败，实际 {s.get('stage')}")
        if "map_relocate" in (completed or []):
            errs.append("paths_budget 失败后不应完成 map_relocate")
    return errs


def mode_single(args):
    root = Path(args.root)
    errs = []
    rc_expected = 0 if args.name in {
        "chain_ok", "cycle_ok", "weak_missing_ok", "terminator_ok",
        "tls_valid", "noexec_fixture_preflight",
    } else 126
    if args.rc != rc_expected:
        errs.append(f"退出码={args.rc}，期望 {rc_expected}")

    out_text = Path(args.stdout).read_text(encoding="utf-8", errors="replace") if args.stdout else ""
    err_text = Path(args.stderr).read_text(encoding="utf-8", errors="replace") if args.stderr else ""
    json_text = Path(args.json).read_text(encoding="utf-8", errors="replace") if Path(args.json).is_file() else ""

    if args.json == args.stdout:
        if err_text:
            errs.append(f"stderr 非空: {err_text[:200]!r}")
    else:
        if out_text.strip():
            errs.append(f"--json 模式 stdout 应为空，实际 {out_text[:120]!r}")

    combined = out_text + "\n" + err_text + "\n" + json_text
    for marker in FORBIDDEN_MARKERS:
        if marker in combined:
            errs.append(f"输出中出现来宾副作用标记 {marker}（预检绝不应执行 ctor/main/dtor）")

    if not json_text.strip():
        errs.append("预检 JSON 文件为空或不存在")
    else:
        try:
            data = json.loads(json_text)
        except json.JSONDecodeError as exc:
            data = None
            errs.append(f"stdout/JSON 不是合法 JSON: {exc}")
        if data is not None:
            errs.extend(case_errors(args.name, data))

    rc_s, out_s, err_s = run_check_schema(root, args.json)
    if rc_s != 0 or out_s != "SCHEMA_OK":
        errs.append(f"check-schema 未通过 (rc={rc_s}): {err_s or out_s}")

    return errs


def mode_determinism(args):
    root = Path(args.root)
    errs = []
    files = [Path(f) for f in args.files]
    raw0 = files[0].read_bytes()
    if not raw0:
        errs.append("第 1 份 JSON 为空（拒绝以 4 份相同空文件冒充逐字节相同）")
    for i, f in enumerate(files):
        raw = f.read_bytes()
        if raw != raw0:
            errs.append(f"第 {i + 1} 份 JSON 与第 1 份不逐字节相同（长度 {len(raw)} vs {len(raw0)}）")
        rc_s, out_s, err_s = run_check_schema(root, f)
        if rc_s != 0:
            errs.append(f"第 {i + 1} 份 JSON 未过 check-schema: {err_s}")

    tool = str(root / "tools/compat_preflight.py")
    for i in range(1, len(files)):
        proc = subprocess.run(
            [sys.executable, "-B", tool, "compare", str(files[0]), str(files[i])],
            stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=10,
        )
        if proc.returncode != 0:
            errs.append(f"compare 退出码非 0: {proc.returncode} {proc.stderr[:200]}")
            continue
        try:
            cmp_res = json.loads(proc.stdout)
        except json.JSONDecodeError as exc:
            errs.append(f"compare 输出非 JSON: {exc}")
            continue
        if cmp_res.get("equivalent") is not True or cmp_res.get("evidence_kind_changed") is not False:
            errs.append(f"compare 报告非等价: {cmp_res.get('summary')}")
    return errs


def mode_json_file(args):
    errs = mode_single(args)
    ref_bytes = Path(args.ref_json).read_bytes()
    out_bytes = Path(args.json).read_bytes()
    if not out_bytes:
        errs.append("--json 输出文件为空（拒绝空文件相等）")
    if out_bytes != ref_bytes or not filecmp.cmp(str(args.json), str(args.ref_json), shallow=False):
        errs.append("--json 文件内容与 stdout 模式 JSON 不一致")
    return errs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", default="single", choices=["single", "determinism", "json-file"])
    ap.add_argument("--root", required=True)
    ap.add_argument("--name", default="")
    ap.add_argument("--json", default="")
    ap.add_argument("--stdout", default="")
    ap.add_argument("--stderr", default="")
    ap.add_argument("--rc", type=int, default=0)
    ap.add_argument("--files", nargs="*", default=[])
    ap.add_argument("--ref-json", default="")
    args = ap.parse_args()

    if args.mode == "determinism":
        errs = mode_determinism(args)
    elif args.mode == "json-file":
        errs = mode_json_file(args)
    else:
        errs = mode_single(args)

    if errs:
        for e in errs:
            print(f"ASSERT_FAIL: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
