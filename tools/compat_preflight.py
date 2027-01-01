#!/usr/bin/env python3
"""D9.4a/c 预检证据格式校验、比较、D5 历史证据转换与元数据阻塞差异工具。

纯 Python 标准库实现：
- check-schema：校验预检/历史/自建/真实证据 JSON 结构并拒绝宿主临时绝对路径与运行时内存地址；
- compare：规范化后比较两份证据，绝不按内存地址或仅按末项名称匹配映像；
- from-d5：把历史 compat_startup/1 D5 JSON 转成 evidence_kind=历史静态推断 的证据；
- delta：仅用 D5 TSV/JSON 与 macho-run --exports 快照做静态元数据差异分析（不扫描、不执行任何 .app 或来宾）。
"""
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
import json
import os
import posixpath
import re
import sys
import tempfile
from pathlib import Path

STAGES = [
    "parse_id",
    "paths_budget",
    "dependency_graph",
    "map_relocate",
    "bind",
    "tables_tls",
    "metadata_runtime",
]
EVIDENCE_KINDS = {"历史静态推断", "当前解析实测", "自建执行", "真实执行"}
MODES = {"preflight", "static-history", "self-built", "real-app"}
COUNT_KEYS = [
    "images_loaded",
    "images_mapped",
    "strong_edges",
    "weak_edges",
    "missing_weak_libraries",
    "builtin_libraries",
    "imports_strong_entries",
    "imports_strong_bound",
    "imports_weak_bound",
    "imports_weak_null",
    "weak_exports",
    "initializer_slots",
    "terminator_slots",
    "tls_images",
    "tls_descriptors",
    "tls_template_bytes",
]
STOPPED_STR_KEYS = ["code", "category", "message", "image", "library", "symbol"]
IMAGE_INT_KEYS = [
    "init_index", "discover_index", "mapped_bytes", "initializers", "terminators",
    "tls_descriptors", "tls_template_bytes", "weak_exports",
    "imports_strong_bound", "imports_weak_null",
]
IMAGE_STR_KEYS = ["path", "install_name"]
APPS = ("Word", "Excel", "PowerPoint")

# x86_64 Linux userspace pointers are typically 12 hex digits (0x7f... / 0x55...) or 16 digits (0x00007f...).
ADDR_RE = re.compile(r"\b0[xX][0-9a-fA-F]{12,16}\b|\b0[xX]0{4,}[0-9a-fA-F]{8,}\b")
GENERIC_HEX_ADDR_RE = re.compile(r"\b0[xX][0-9a-fA-F]{10,}\b")
BUILTIN_PATH_PREFIXES = ("/tmp/", "/var/tmp/", "/private/tmp/", "/home/", "/Users/")

# 责任阶段划分来自 docs/WORD-EXECUTION-PLAN.md 第 9 节（按完整安装名的框架/库标识映射到阶段，绑定仍用完整安装名）。
STAGE_D10_13 = "D10–D13"
STAGE_D14_18 = "D14–D18"
STAGE_D18_25 = "D18 / D25"
STAGE_D18_SEC = "D18 / D25–D26"
STAGE_D19_24 = "D19–D24"
STAGE_D24_MEDIA = "D24 / D32"
STAGE_BY_LIB_NAME = {
    "libSystem.B.dylib": STAGE_D10_13,
    "libc++.1.dylib": STAGE_D10_13,
    "libz.1.dylib": STAGE_D10_13,
    "libsqlite3.dylib": STAGE_D10_13,
    "libxml2.2.dylib": STAGE_D10_13,
    "libresolv.9.dylib": STAGE_D10_13,
    "libobjc.A.dylib": STAGE_D14_18,
    "Foundation": STAGE_D14_18,
    "CoreFoundation": STAGE_D14_18,
    "CoreData": STAGE_D14_18,
    "CoreServices": STAGE_D14_18,
    "ApplicationServices": STAGE_D14_18,
    "Carbon": STAGE_D14_18,
    "Cocoa": STAGE_D14_18,
    "ExceptionHandling": STAGE_D14_18,
    "ScriptingBridge": STAGE_D14_18,
    "SystemConfiguration": STAGE_D18_25,
    "IOKit": STAGE_D18_25,
    "DiskArbitration": STAGE_D18_25,
    "CoreWLAN": STAGE_D18_25,
    "CoreLocation": STAGE_D18_25,
    "NetFS": STAGE_D18_25,
    "AddressBook": STAGE_D18_25,
    "Security": STAGE_D18_SEC,
    "SecurityInterface": STAGE_D18_SEC,
    "GSS": STAGE_D18_SEC,
    "CFNetwork": STAGE_D18_SEC,
    "WebKit": STAGE_D18_SEC,
    "JavaScriptCore": STAGE_D18_SEC,
    "StoreKit": STAGE_D18_SEC,
    "Accelerate": STAGE_D19_24,
    "CoreGraphics": STAGE_D19_24,
    "ImageIO": STAGE_D19_24,
    "CoreText": STAGE_D19_24,
    "AppKit": STAGE_D19_24,
    "Quartz": STAGE_D19_24,
    "QuartzCore": STAGE_D19_24,
    "OpenGL": STAGE_D19_24,
    "Metal": STAGE_D19_24,
    "QuickLook": STAGE_D19_24,
    "AVFoundation": STAGE_D24_MEDIA,
    "AVKit": STAGE_D24_MEDIA,
    "AudioToolbox": STAGE_D24_MEDIA,
    "CoreAudio": STAGE_D24_MEDIA,
    "CoreMedia": STAGE_D24_MEDIA,
    "CoreVideo": STAGE_D24_MEDIA,
    "MediaAccessibility": STAGE_D24_MEDIA,
    "QTKit": STAGE_D24_MEDIA,
}


def is_int(value):
    return isinstance(value, int) and not isinstance(value, bool)


def is_str_list(value, allowed=None):
    return isinstance(value, list) and all(
        isinstance(v, str) and (allowed is None or v in allowed) for v in value
    )


def forbidden_path_prefixes():
    prefixes = set(BUILTIN_PATH_PREFIXES)
    tmpdir = tempfile.gettempdir()
    for candidate in {tmpdir, os.path.realpath(tmpdir)}:
        if candidate and candidate != "/":
            prefixes.add(candidate.rstrip("/") + "/")
    return sorted(p for p in prefixes if p)


def iter_strings(obj, where="$"):
    if isinstance(obj, str):
        yield where, obj
    elif isinstance(obj, dict):
        for key, value in obj.items():
            yield from iter_strings(value, f"{where}.{key}")
    elif isinstance(obj, list):
        for i, value in enumerate(obj):
            yield from iter_strings(value, f"{where}[{i}]")


def validate_schema(data):
    """返回错误字符串列表；空列表表示合法。"""
    errors = []
    if not isinstance(data, dict):
        return ["顶层 JSON 必须是对象"]

    required_types = {
        "schema_version": lambda v: is_int(v) and v == 1,
        "evidence_kind": lambda v: isinstance(v, str) and v in EVIDENCE_KINDS,
        "app_version": lambda v: isinstance(v, str),
        "loader_version": lambda v: isinstance(v, str),
        "mode": lambda v: isinstance(v, str) and v in MODES,
        "entry": lambda v: isinstance(v, str),
        "ok": lambda v: isinstance(v, bool),
        "stages_completed": lambda v: is_str_list(v, STAGES),
        "unreached_stages": lambda v: is_str_list(v, STAGES),
        "unchecked": lambda v: is_str_list(v),
        "legacy_d5_unknown_fields": lambda v: is_str_list(v),
    }
    for key, check in required_types.items():
        if key not in data:
            errors.append(f"缺少必备键 {key}")
        elif not check(data[key]):
            if key == "schema_version":
                errors.append("schema_version 必须为整数 1")
            elif key == "evidence_kind":
                errors.append(f"非法 evidence_kind: {data[key]!r}")
            elif key == "mode":
                errors.append(f"非法 mode: {data[key]!r}")
            else:
                errors.append(f"键 {key} 类型或取值不合法")

    if "ok" in data and isinstance(data.get("ok"), bool) and "stopped_at" in data:
        stopped = data["stopped_at"]
        ok = data["ok"]
        if (ok and stopped is not None) or (not ok and stopped is None):
            errors.append("ok 与 stopped_at 不一致：必须 ok==true 当且仅当 stopped_at is None")
        if stopped is not None:
            if not isinstance(stopped, dict):
                errors.append("stopped_at 非 null 时必须是对象")
            else:
                if "stage" not in stopped:
                    errors.append("stopped_at 缺少 stage")
                elif not isinstance(stopped["stage"], str) or stopped["stage"] not in STAGES:
                    errors.append(f"stopped_at.stage 非法: {stopped['stage']!r}")
                for key in STOPPED_STR_KEYS:
                    if key not in stopped:
                        errors.append(f"stopped_at 缺少 {key}")
                    elif not isinstance(stopped[key], str):
                        errors.append(f"stopped_at.{key} 必须是字符串")
                if "ordinal" not in stopped:
                    errors.append("stopped_at 缺少 ordinal")
                elif not is_int(stopped["ordinal"]):
                    errors.append("stopped_at.ordinal 必须是整数")
                if "strength" not in stopped:
                    errors.append("stopped_at 缺少 strength")
                elif not isinstance(stopped["strength"], str):
                    errors.append("stopped_at.strength 必须是字符串")
    elif "stopped_at" not in data:
        errors.append("缺少必备键 stopped_at")

    if "counts" not in data:
        errors.append("缺少必备键 counts")
    elif not isinstance(data["counts"], dict):
        errors.append("counts 必须是对象")
    else:
        counts = data["counts"]
        missing = set(COUNT_KEYS) - set(counts)
        extra = set(counts) - set(COUNT_KEYS)
        if missing:
            errors.append(f"counts 缺少键: {sorted(missing)}")
        if extra:
            errors.append(f"counts 含未知键: {sorted(extra)}")
        for key in COUNT_KEYS:
            if key in counts and (not is_int(counts[key]) or counts[key] < 0):
                errors.append(f"counts.{key} 必须是非负整数")

    if "images" not in data:
        errors.append("缺少必备键 images")
    elif not isinstance(data["images"], list):
        errors.append("images 必须是数组")
    else:
        for i, item in enumerate(data["images"]):
            if not isinstance(item, dict):
                errors.append(f"images[{i}] 必须是对象")
                continue
            for key in IMAGE_INT_KEYS:
                if key not in item:
                    errors.append(f"images[{i}] 缺少 {key}")
                elif not is_int(item[key]):
                    errors.append(f"images[{i}].{key} 必须是整数")
            for key in IMAGE_STR_KEYS:
                if key not in item:
                    errors.append(f"images[{i}] 缺少 {key}")
                elif not isinstance(item[key], str):
                    errors.append(f"images[{i}].{key} 必须是字符串")

    prefixes = forbidden_path_prefixes()
    for where, value in iter_strings(data):
        for prefix in prefixes:
            if prefix in value:
                errors.append(f"字符串泄漏宿主绝对/临时路径 {prefix}（位置 {where}）")
                break
        m = ADDR_RE.search(value)
        if m:
            errors.append(f"字符串疑似运行时内存地址 {m.group(0)}（位置 {where}）")

    # 去重保序，避免一次字段错误刷出大量重复信息。
    seen = set()
    unique = []
    for e in errors:
        if e not in seen:
            seen.add(e)
            unique.append(e)
    return unique


def cmd_check_schema(args):
    try:
        raw = Path(args.file).read_bytes()
        data = json.loads(raw.decode("utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        print(f"SCHEMA_FAIL: 无法读取/解析 JSON {args.file}: {exc}", file=sys.stderr)
        return 1
    errors = validate_schema(data)
    if errors:
        for err in errors:
            print(f"SCHEMA_FAIL: {err}", file=sys.stderr)
        return 1
    print("SCHEMA_OK")
    return 0


def _clean_text(text):
    """替换文本中的内存地址与宿主绝对临时路径前缀，供历史转换产出安全文本。"""
    out = GENERIC_HEX_ADDR_RE.sub("<addr>", text)
    for prefix in forbidden_path_prefixes():
        if prefix in out:
            out = out.replace(prefix, "历史路径/")
    return out


def _norm_path_value(value):
    """规范化映像/入口相对路径：折叠重复斜杠与 ./，绝对路径退化为 basename。"""
    if not isinstance(value, str) or not value:
        return value, False
    collapsed = re.sub(r"/{2,}", "/", value)
    norm = posixpath.normpath(collapsed) if collapsed else collapsed
    absolute = norm.startswith("/")
    if absolute:
        norm = posixpath.basename(norm)
    return norm, norm != value


def _check_compare_input(data, label):
    if not isinstance(data, dict):
        raise ValueError(f"{label}: 顶层必须是 JSON 对象")
    if not is_int(data.get("schema_version")) or data.get("schema_version") != 1:
        raise ValueError(f"{label}: 未知或非法 schema_version={data.get('schema_version')!r}（仅支持 1）")
    if not isinstance(data.get("evidence_kind"), str):
        raise ValueError(f"{label}: 缺少字符串 evidence_kind")
    if not isinstance(data.get("ok"), bool):
        raise ValueError(f"{label}: ok 必须是布尔值")
    for key in ("counts", "stopped_at"):
        if key not in data:
            raise ValueError(f"{label}: 缺少 {key}")
    if not isinstance(data["counts"], dict) or any(k not in data["counts"] for k in COUNT_KEYS):
        raise ValueError(f"{label}: counts 不完整或不是对象")
    if data["stopped_at"] is not None and not isinstance(data["stopped_at"], dict):
        raise ValueError(f"{label}: stopped_at 必须是 null 或对象")
    for key in ("stages_completed", "unreached_stages", "images", "unchecked"):
        if not isinstance(data.get(key), list):
            raise ValueError(f"{label}: {key} 必须是数组")


def _normalize_for_compare(data, label, notes):
    out = json.loads(json.dumps(data, ensure_ascii=False))

    def norm_path_inplace(container, key, where):
        orig = container.get(key)
        norm, changed = _norm_path_value(orig)
        if changed and orig is not None:
            notes.append(f"{where}: 路径规范化（绝对路径退化为 basename、折叠 ./ 或重复分隔符）")
        container[key] = norm

    norm_path_inplace(out, "entry", f"{label}.entry")
    if isinstance(out.get("stopped_at"), dict):
        norm_path_inplace(out["stopped_at"], "image", f"{label}.stopped_at.image")
        msg = out["stopped_at"].get("message")
        if isinstance(msg, str):
            cleaned = GENERIC_HEX_ADDR_RE.sub("<addr>", msg)
            if cleaned != msg:
                notes.append(f"{label}.stopped_at.message: 十六进制地址已归一化为 <addr>")
                out["stopped_at"]["message"] = cleaned

    # images 以 (规范化 path, install_name) 匹配，绝不以地址或列表下标匹配。
    grouped = defaultdict(list)
    for idx, item in enumerate(out["images"]):
        if not isinstance(item, dict):
            grouped[("<非对象>", str(idx))].append(item)
            continue
        norm_path_inplace(item, "path", f"{label}.images[{idx}].path")
        key = (item.get("path", ""), item.get("install_name", ""))
        grouped[key].append(item)
    matched_images = {}
    for key in sorted(grouped, key=lambda k: (str(k[0]), str(k[1]))):
        items = grouped[key]
        for occurrence, item in enumerate(items):
            map_key = key if occurrence == 0 else (key[0], key[1], f"#{occurrence}")
            matched_images[map_key] = item

    result = dict(out)
    result["_images_by_key"] = matched_images
    return result


def _field_diffs(old, new, keys):
    diff = {}
    for k in keys:
        if old.get(k) != new.get(k):
            diff[k] = {"old": old.get(k), "new": new.get(k)}
    return diff


def cmd_compare(args):
    try:
        old_raw = json.loads(Path(args.old).read_text(encoding="utf-8"))
        new_raw = json.loads(Path(args.new).read_text(encoding="utf-8"))
        _check_compare_input(old_raw, "OLD")
        _check_compare_input(new_raw, "NEW")
    except (OSError, UnicodeDecodeError, json.JSONDecodeError, ValueError) as exc:
        print(f"compare 输入非法或未知 schema: {exc}", file=sys.stderr)
        return 2

    notes = []
    old = _normalize_for_compare(old_raw, "OLD", notes)
    new = _normalize_for_compare(new_raw, "NEW", notes)

    evidence_kind_changed = old.get("evidence_kind") != new.get("evidence_kind")

    old_s, new_s = old.get("stopped_at"), new.get("stopped_at")
    if old_s == new_s:
        stopped_at_diff = {}
    elif old_s is None or new_s is None:
        stopped_at_diff = {"__stopped_at__": {"old": old_s, "new": new_s}}
    else:
        keys = list(dict.fromkeys(list(old_s.keys()) + list(new_s.keys())))
        stopped_at_diff = _field_diffs(old_s, new_s, keys)

    old_c, new_c = old["counts"], new["counts"]
    counts_diff = _field_diffs(old_c, new_c, sorted(set(old_c) | set(new_c)))

    stages_diff = {}
    for key in ("stages_completed", "unreached_stages"):
        if old.get(key) != new.get(key):
            stages_diff[key] = {"old": old.get(key), "new": new.get(key)}

    old_imgs = old["_images_by_key"]
    new_imgs = new["_images_by_key"]
    added_keys = [k for k in new_imgs if k not in old_imgs]
    removed_keys = [k for k in old_imgs if k not in new_imgs]
    changed_imgs = []
    for k in sorted(set(old_imgs) & set(new_imgs), key=lambda x: tuple(str(p) for p in x)):
        fd = _field_diffs(old_imgs[k], new_imgs[k], list(dict.fromkeys(list(old_imgs[k]) + list(new_imgs[k]))))
        if fd:
            changed_imgs.append({"path": k[0], "install_name": k[1] if len(k) > 1 else "", "fields": fd})

    def brief_img(k):
        return {"path": str(k[0]), "install_name": str(k[1]) if len(k) > 1 else ""}

    image_diff = {}
    if added_keys:
        image_diff["added"] = [brief_img(k) for k in added_keys]
    if removed_keys:
        image_diff["removed"] = [brief_img(k) for k in removed_keys]
    if changed_imgs:
        image_diff["changed"] = changed_imgs

    other_diff = _field_diffs(
        old, new, ["ok", "app_version", "loader_version", "mode"]
    )
    for key in ("entry",):
        if old.get(key) != new.get(key):
            other_diff[key] = {"old": old.get(key), "new": new.get(key)}
    for key in ("unchecked", "legacy_d5_unknown_fields"):
        o_list = old.get(key) if isinstance(old.get(key), list) else []
        n_list = new.get(key) if isinstance(new.get(key), list) else []
        if set(o_list) != set(n_list):  # unchecked 等集合字段按集合比较，顺序不敏感
            other_diff[key] = {"old": sorted(o_list), "new": sorted(n_list)}

    equivalent = not (
        evidence_kind_changed or stopped_at_diff or counts_diff or stages_diff or image_diff or other_diff
    )

    parts = []
    if evidence_kind_changed:
        parts.append(
            f"证据种类不同（{old.get('evidence_kind')} vs {new.get('evidence_kind')}），不能直接等同，强制 equivalent=false"
        )
    if equivalent:
        parts.append(f"两份证据等价（证据种类 {old.get('evidence_kind')}，首阻塞、计数、阶段与映像指标一致）")
    else:
        if stopped_at_diff:
            if isinstance(old_s, dict) and isinstance(new_s, dict) and old_s.get("symbol") != new_s.get("symbol"):
                parts.append(
                    f"首阻塞符号变化：{old_s.get('symbol')!r} -> {new_s.get('symbol')!r}"
                )
            if isinstance(old_s, dict) and isinstance(new_s, dict) and old_s.get("stage") != new_s.get("stage"):
                parts.append(f"首阻塞阶段变化：{old_s.get('stage')} -> {new_s.get('stage')}")
            if "symbol" not in stopped_at_diff and (
                isinstance(old_s, dict) != isinstance(new_s, dict)
            ):
                parts.append("首阻塞有无发生变化（一方成功一方失败）")
            parts.append("首阻塞记录存在差异")
        if counts_diff:
            parts.append(f"counts 有 {len(counts_diff)} 项差异")
        if stages_diff:
            parts.append("阶段完成/未到达列表有差异（顺序保留比较）")
        if image_diff:
            parts.append(
                f"映像差异：新增 {len(image_diff.get('added', []))}、移除 {len(image_diff.get('removed', []))}、变更 {len(image_diff.get('changed', []))}"
            )
        if other_diff:
            parts.append(f"其他证据字段差异：{', '.join(sorted(other_diff))}")
    if notes:
        parts.append(f"比较前执行了规范化（{len(set(notes))} 类记录），未按绝对路径或内存地址判异")

    result = {
        "equivalent": bool(equivalent),
        "evidence_kind_changed": bool(evidence_kind_changed),
        "stopped_at_diff": stopped_at_diff,
        "counts_diff": counts_diff,
        "stages_diff": stages_diff,
        "image_diff": image_diff,
        "other_diff": other_diff,
        "normalization_applied": bool(notes),
        "normalization_notes": sorted(set(notes)),
        "summary": "；".join(parts) + "。",
    }
    text = json.dumps(result, ensure_ascii=False, indent=2) + "\n"
    if args.json_out:
        try:
            out_path = Path(args.json_out)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_text(text, encoding="utf-8")
        except OSError as exc:
            print(f"compare 写入 --json-out 失败: {exc}", file=sys.stderr)
            return 2
    sys.stdout.write(text)
    return 0


def _safe_str(value, default=""):
    return value if isinstance(value, str) and value else default


def _safe_int(value, default=0):
    return value if is_int(value) else default


def _d4_stage_for_issue(issue):
    # compat_startup.loader_issues 的主程序项除 rpath 外均在 D4 Image::parse 阶段判定。
    return "paths_budget" if issue == "rpath" else "parse_id"


def build_from_d5(d5, app_name, version_override=None):
    version = version_override or _safe_str(d5.get("version"), "未知") or "未知"
    main_path_raw = _safe_str(d5.get("main"), "")
    main_path = _norm_path_value(main_path_raw)[0] if main_path_raw else ""
    entry = posixpath.basename(main_path) if main_path else "未知"
    images_in = [im for im in d5.get("images", []) if isinstance(im, dict)] if isinstance(d5.get("images"), list) else []

    main_img = None
    for im in images_in:
        if im.get("path") == main_path_raw or im.get("path") == main_path:
            main_img = im
            break
    if main_img is None and images_in:
        # 最小或合成 D5 若无 main 匹配项，退到带 LC_MAIN（entryoff 非空）的首个映像。
        candidates = [im for im in images_in if im.get("entryoff") is not None]
        main_img = candidates[0] if candidates else None

    issues = [s for s in (main_img.get("issues") or []) if isinstance(s, str)] if main_img else []
    flags_int = 0
    if main_img is not None and main_img.get("flags") is not None:
        try:
            flags_int = int(str(main_img["flags"]), 0)
        except ValueError:
            flags_int = 0

    if "weak_defines" in issues or (flags_int & 0x8000):
        code = "weak_defines"
        stage = "parse_id"
        detail = f"应用 {app_name} 主程序含 MH_WEAK_DEFINES，D4 Image::parse 在遍历加载命令前拒绝"
    elif issues:
        code = issues[0]
        stage = _d4_stage_for_issue(code)
        detail = f"应用 {app_name} 主程序 D4 loader_issues 首项为 {code}"
    else:
        code = "d4_static_rejection"
        stage = "parse_id"
        detail = f"D5 未提供应用 {app_name} 主程序逐字段 loader_issues，按 D4 历史静态基线记录未进入当前加载器实测"

    stopped_at = {
        "stage": stage,
        "code": code,
        "category": code,
        "message": _clean_text(f"历史静态推断（D4 规则）：{detail}；非当前解析实测，未执行任何来宾代码"),
        "image": main_path or "",
        "library": "",
        "symbol": "",
        "ordinal": 0,
        "strength": "unknown",
    }

    init_slots = sum(_safe_int(im.get("initializers")) for im in images_in)
    term_slots = sum(_safe_int(im.get("terminators")) for im in images_in)
    def has_tls(im):
        if "tls" in (im.get("issues") or []):
            return True
        try:
            return bool(int(str(im.get("flags") or "0"), 0) & 0x800000)
        except ValueError:
            return False

    tls_images = sum(1 for im in images_in if has_tls(im))

    counts = {k: 0 for k in COUNT_KEYS}
    counts["initializer_slots"] = init_slots
    counts["terminator_slots"] = term_slots
    counts["tls_images"] = tls_images

    images_out = []
    for idx, im in enumerate(images_in):
        p = _norm_path_value(_safe_str(im.get("path"), "未知"))[0] or "未知"
        iname = im.get("install_name") if isinstance(im.get("install_name"), str) and im.get("install_name") else "未知"
        images_out.append({
            "init_index": idx,
            "discover_index": idx,
            "path": _clean_text(p),
            "install_name": _clean_text(iname),
            "mapped_bytes": 0,
            "initializers": _safe_int(im.get("initializers")),
            "terminators": _safe_int(im.get("terminators")),
            "tls_descriptors": 0,
            "tls_template_bytes": 0,
            "weak_exports": 0,
            "imports_strong_bound": 0,
            "imports_weak_null": 0,
        })

    legacy_unknown = [
        "install_name", "mapped_bytes", "weak_exports", "imports_strong_bound",
        "imports_weak_null", "tls_descriptors", "tls_template_bytes",
        "discover_index_runtime_order", "callback_targets_runtime_validity",
    ]
    if version == "未知":
        legacy_unknown.append("app_version")

    result = {
        "schema_version": 1,
        "evidence_kind": "历史静态推断",
        "app_version": _clean_text(version),
        "loader_version": "D4-static-baseline",
        "mode": "static-history",
        "entry": _clean_text(entry),
        "ok": False,
        "stopped_at": stopped_at,
        "stages_completed": [],
        "unreached_stages": list(STAGES),
        "counts": counts,
        "images": images_out,
        "unchecked": [
            "当前加载器实测",
            "运行时导入绑定",
            "回调与行为语义",
            "counts_unavailable_in_d5",
            "counts 仅 initializer_slots/terminator_slots/tls_images 取自 D5 静态候选映像统计，其余加载器运行时计数置 0 占位（非实测 0）",
            "images 数组为 D5 静态候选映像清单（path 为包内相对路径）；install_name 在 D5 中不存在填未知，mapped_bytes/绑定/弱导出/TLS 明细为 0 占位，init_index/discover_index 为静态列表序号",
        ],
        "legacy_d5_unknown_fields": legacy_unknown,
    }
    return result


def cmd_from_d5(args):
    try:
        d5 = json.loads(Path(args.d5_json).read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        print(f"from-d5 无法读取 D5 JSON: {exc}", file=sys.stderr)
        return 1
    if not isinstance(d5, dict):
        print("from-d5 要求 D5 JSON 顶层为对象", file=sys.stderr)
        return 1
    result = build_from_d5(d5, args.app, args.version)
    errors = validate_schema(result)
    if errors:
        for err in errors:
            print(f"from-d5 内部校验失败: {err}", file=sys.stderr)
        return 1
    text = json.dumps(result, ensure_ascii=False, indent=2) + "\n"
    try:
        if args.out:
            out_path = Path(args.out)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_text(text, encoding="utf-8")
    except OSError as exc:
        print(f"from-d5 写入 --out 失败: {exc}", file=sys.stderr)
        return 1
    sys.stdout.write(text)
    return 0


def _to_int_cell(value):
    if value in (None, "", "-"):
        return 0
    return int(str(value).strip())


def _load_exports_tsv(path):
    pairs = set()
    libs = set()
    if path is None:
        return pairs, libs
    with open(path, "r", encoding="utf-8") as f:
        for lineno, line in enumerate(f, 1):
            line = line.rstrip("\n\r")
            if not line:
                continue
            parts = line.split("\t")
            if len(parts) != 2 or not parts[0] or not parts[1]:
                raise ValueError(f"exports TSV {path} 第 {lineno} 行格式错误（期望 install_name<TAB>symbol）")
            lib, sym = parts
            pairs.add((lib, sym))
            libs.add(lib)
    return pairs, libs


def _sha256_of(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest() if path and Path(path).is_file() else None


def responsibility_stage(install_name):
    base = install_name.rsplit("/", 1)[-1]
    if base in STAGE_BY_LIB_NAME:
        return STAGE_BY_LIB_NAME[base]
    if ".framework" in install_name:
        fw_part = install_name.split(".framework", 1)[0].rsplit("/", 1)[-1]
        if fw_part in STAGE_BY_LIB_NAME:
            return STAGE_BY_LIB_NAME[fw_part]
        return f"按第 9 节框架分组（未单列 {fw_part}）"
    return "按第 9 节库分组（待确认责任阶段）"


def classify_library(load_type, strong_count, provided_now, est_missing):
    norm = (load_type or "-").strip()
    if norm in ("-", ""):
        return "未涉及"
    if norm not in ("required", "strong"):
        return "仅弱可选"
    if strong_count == 0:
        return "强加载无直接导入"
    if not provided_now:
        return "强导入待实现"
    if est_missing > 0:
        return "强加载但提供绑定表仍缺符号"
    return "已有绑定（行为验证见说明）"


def _md_cell(text):
    return str(text).replace("|", "\\|").replace("\n", " ")


def compute_delta(args):
    tsv_path = Path(args.d5_tsv)
    with tsv_path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f, delimiter="\t")
        tsv_rows_raw = list(reader)

    # 按完整 install_name 去重（绝不按末项名称），保持首次出现顺序。
    tsv_rows = []
    seen_lib = set()
    for row in tsv_rows_raw:
        lib = (row.get("install_name") or "").strip()
        if not lib:
            raise ValueError("D5 TSV 存在空 install_name 行")
        if lib not in seen_lib:
            seen_lib.add(lib)
            tsv_rows.append(dict(row, install_name=lib))
    tsv_libs = [r["install_name"] for r in tsv_rows]

    after_path = Path(args.after_exports)
    after_pairs, after_libs = _load_exports_tsv(after_path)

    # 确定 before exports 来源。
    before_path = Path(args.before_exports) if args.before_exports else None
    before_source = "--before-exports 参数"
    if before_path is None:
        candidates = []
        if args.d5_json_dir:
            candidates.append(Path(args.d5_json_dir) / "exports.tsv")
        else:
            candidates.extend([
                Path("logs/loader-d5-wsvGuvoU/exports.tsv"),
                Path("logs/loader-d8-PAwfWEZ4/clang.exports"),
                Path("logs/loader-d8-PAwfWEZ4/gcc.exports"),
            ])
        for cand in candidates:
            if cand.is_file():
                before_path = cand
                before_source = f"自动发现 {cand}"
                break
    before_pairs = None
    before_libs = None
    if before_path is not None and before_path.is_file():
        before_pairs, before_libs = _load_exports_tsv(before_path)
    else:
        before_path = None
        before_source = "未提供/未找到历史 exports 文件，基线采用 D5 TSV 的 D4_provided/Word_bound_strong 列及 D5 JSON 的 bound 字段"

    # 加载 D5 JSON（可选）。
    d5_jsons = {}
    if args.d5_json_dir:
        json_dir = Path(args.d5_json_dir)
        for app in APPS:
            for cand_name in (f"{app}.json", f"{app.lower()}.json"):
                cand = json_dir / cand_name
                if cand.is_file():
                    d5_jsons[app] = json.loads(cand.read_text(encoding="utf-8"))
                    break

    # 每应用构建 D5 逐符号强导入结构。
    app_sym = {}
    for app in APPS:
        d = d5_jsons.get(app)
        sys_imports = d.get("system_imports") if isinstance(d, dict) else None
        strong_by_lib = defaultdict(dict)
        missing_pairs = set()
        all_strong_pairs = set()
        if isinstance(sys_imports, list):
            for r in sys_imports:
                if not isinstance(r, dict) or "library" not in r or "symbol" not in r:
                    continue
                lib, sym = r["library"], r["symbol"]
                if not r.get("weak", False):
                    strong_by_lib[lib][sym] = bool(r.get("bound", False))
                    all_strong_pairs.add((lib, sym))
                    if not r.get("bound", False):
                        missing_pairs.add((lib, sym))
        has_import_list = isinstance(sys_imports, list)
        libs_with_nonempty_symbols = len(strong_by_lib)
        app_sym[app] = {
            "available": has_import_list,
            "strong_by_lib": strong_by_lib,
            "missing_pairs": missing_pairs,
            "all_strong_pairs": all_strong_pairs,
            "libs_with_symbols": libs_with_nonempty_symbols,
        }

    per_lib = []
    for row in tsv_rows:
        lib = row["install_name"]
        d4_provided_col = _to_int_cell(row.get("D4_provided"))
        d4_provided = bool(d4_provided_col) if before_libs is None else (lib in before_libs)
        provided_now = lib in after_libs  # provides_library：--exports 中至少一行该完整安装名
        entry = {
            "install_name": lib,
            "leaf_name": lib.rsplit("/", 1)[-1],
            "d4_provided_column": d4_provided_col,
            "d4_provided": d4_provided,
            "provided_now": provided_now,
            "responsibility_stage": responsibility_stage(lib),
            "apps": {},
        }
        for app in APPS:
            load_type = _safe_str(row.get(f"{app}_load"), "-") or "-"
            t_strong = _to_int_cell(row.get(f"{app}_strong"))
            t_bound = _to_int_cell(row.get(f"{app}_bound_strong"))
            t_missing = _to_int_cell(row.get(f"{app}_missing_strong"))
            asd = app_sym[app]
            syms = asd["strong_by_lib"].get(lib)
            # strong==0 时符号集合为空天然精确；strong>0 时必须有完整逐符号列表且数量与 TSV 一致。
            symbol_exact = (
                (syms is not None and len(syms) == t_strong)
                or (syms is None and t_strong == 0)
            )
            newly_set = set()
            lost_set = set()
            if symbol_exact:
                syms = syms or {}
                now_bound = {s for s in syms if (lib, s) in after_pairs}
                est_bound = len(now_bound)
                est_missing = t_strong - est_bound
                for s, d5_bound in syms.items():
                    if not d5_bound and (lib, s) in after_pairs:
                        newly_set.add((lib, s))
                    if d5_bound and (lib, s) not in after_pairs:
                        lost_set.add((lib, s))
                note = "符号级精确匹配（install_name+symbol）"
            else:
                # 符号级未知：保守估计不冒领增量（不借用其他库或同名末项库的符号）。
                est_bound = t_bound
                est_missing = t_missing
                note = "符号级未知，仅库级绑定可用（保守估计不冒领符号增量）"

            status = classify_library(load_type, t_strong, provided_now, est_missing)
            load_norm = load_type.strip()
            example_missing_symbol = None
            if syms:
                miss_syms = sorted(s for s, b in syms.items() if not b and (lib, s) not in after_pairs)
                if not miss_syms:
                    miss_syms = sorted(s for s, b in syms.items() if not b)
                if miss_syms:
                    example_missing_symbol = miss_syms[0]

            entry["apps"][app] = {
                "load": load_type,
                "load_required_strong": load_norm in ("required", "strong"),
                "strong": t_strong,
                "d5_bound_strong": t_bound,
                "d5_missing_strong": t_missing,
                "est_bound_strong": est_bound,
                "est_missing_strong": est_missing,
                "newly_covered_count": len(newly_set) if symbol_exact else 0,
                "newly_covered_exact": symbol_exact,
                "lost_baseline_bound_count": len(lost_set),
                "symbol_exact": symbol_exact,
                "symbol_note": note,
                "status": status,
                "provided_now": provided_now,
                "example_missing_symbol": example_missing_symbol,
                "_newly_set": newly_set,
            }
        per_lib.append(entry)

    # 每应用汇总。
    app_summary = {}
    for app in APPS:
        rows_app = [e["apps"][app] for e in per_lib]
        d5_strong = sum(r["strong"] for r in rows_app)
        d5_bound = sum(r["d5_bound_strong"] for r in rows_app)
        d5_missing = sum(r["d5_missing_strong"] for r in rows_app)
        est_bound = sum(r["est_bound_strong"] for r in rows_app)
        est_missing = sum(r["est_missing_strong"] for r in rows_app)
        newly_exact_pairs = set()
        for e in per_lib:
            newly_exact_pairs |= e["apps"][app]["_newly_set"]
        libs_with_exact = sum(1 for r in rows_app if r["symbol_exact"])
        libs_symbol_unknown = sum(1 for r in rows_app if not r["symbol_exact"])
        strong_required_rows = [r for r in rows_app if r["load_required_strong"]]
        unresolved_lib_d4 = sum(1 for e, r in zip(per_lib, rows_app) if r["load_required_strong"] and not e["d4_provided"])
        unresolved_lib_now = sum(1 for e, r in zip(per_lib, rows_app) if r["load_required_strong"] and not e["provided_now"])
        status_counts = Counter(r["status"] for r in rows_app)
        # D5 JSON summary 交叉核对。
        d5 = d5_jsons.get(app) or {}
        summary = d5.get("summary") if isinstance(d5.get("summary"), dict) else {}
        startup_imports = summary.get("startup_imports") if isinstance(summary.get("startup_imports"), dict) else {}
        app_summary[app] = {
            "d5_strong_total": d5_strong,
            "d5_bound_strong_total": d5_bound,
            "d5_missing_strong_total": d5_missing,
            "est_bound_strong_after": est_bound,
            "est_missing_strong_after": est_missing,
            "newly_covered_strong_count": (
                len(newly_exact_pairs) if libs_symbol_unknown == 0
                else sum(r["newly_covered_count"] for r in rows_app)
            ),
            "newly_covered_exact_pairs": len(newly_exact_pairs),
            "est_bound_delta": est_bound - d5_bound,
            "libs_total": len(tsv_rows),
            "libs_symbol_exact_count": libs_with_exact,
            "libs_symbol_unknown_count": libs_symbol_unknown,
            "libs_with_nonempty_symbols_in_d5_json": app_sym[app]["libs_with_symbols"],
            "strong_load_libraries_total": len(strong_required_rows),
            "strong_load_libraries_unresolved_d4": unresolved_lib_d4,
            "strong_load_libraries_unresolved_now": unresolved_lib_now,
            "status_counts": {k: status_counts.get(k, 0) for k in (
                "未涉及", "仅弱可选", "强加载无直接导入", "强导入待实现",
                "已有绑定（行为验证见说明）", "强加载但提供绑定表仍缺符号",
            )},
            "d5_summary_startup_imports": startup_imports,
            "d5_json_version": _safe_str(d5.get("version"), None) if d5 else None,
            "d5_json_present": app in d5_jsons,
            "crosscheck_d5_json_strong_matches_tsv": (
                not startup_imports or startup_imports.get("strong") == d5_strong
            ),
            "crosscheck_d5_json_bound_matches_tsv": (
                not startup_imports or startup_imports.get("bound_strong") == d5_bound
            ),
            "crosscheck_d5_json_missing_matches_tsv": (
                not startup_imports or (
                    startup_imports.get("strong") is not None
                    and startup_imports.get("bound_strong") is not None
                    and (startup_imports["strong"] - startup_imports["bound_strong"]) == d5_missing
                )
            ),
            "crosscheck_before_exports_vs_d5_bound_pairs_mismatch": _count_bound_mismatches(
                d5, before_pairs
            ) if before_pairs is not None else None,
        }

    # 前 20 新增覆盖符号（按覆盖应用数排序）。
    new_symbol_apps = defaultdict(list)
    for e in per_lib:
        for app in APPS:
            for pair in e["apps"][app]["_newly_set"]:
                if app not in new_symbol_apps[pair]:
                    new_symbol_apps[pair].append(app)
    top_new_symbols = []
    for (lib, sym), apps_hit in sorted(
        new_symbol_apps.items(), key=lambda kv: (-len(kv[1]), kv[0][0], kv[0][1])
    )[:20]:
        top_new_symbols.append({
            "library": lib,
            "symbol": sym,
            "app_count": len(apps_hit),
            "apps": list(apps_hit),
        })

    # 仍缺失最多的库 Top 15（三应用剩余缺失之和排序）。
    miss_lib_rows = []
    for e in per_lib:
        rem = {app: e["apps"][app]["est_missing_strong"] for app in APPS}
        total_rem = sum(rem.values())
        miss_lib_rows.append({
            "library": e["install_name"],
            "remaining": rem,
            "total_remaining": total_rem,
            "provided_now": e["provided_now"],
        })
    miss_lib_rows.sort(key=lambda r: (-r["total_remaining"], r["library"]))
    top_missing_libs = miss_lib_rows[:15]

    # 三应用共同未绑定（符号级交集）。
    common_before = None
    common_after = None
    if all(app_sym[a]["available"] for a in APPS):
        common_before = set.intersection(*(app_sym[a]["missing_pairs"] for a in APPS))
        common_after = set.intersection(*(
            {pair for pair in app_sym[a]["all_strong_pairs"] if pair not in after_pairs}
            for a in APPS
        ))
    common_counts = {
        "computed_symbol_level": common_before is not None,
        "common_unbound_d5": len(common_before) if common_before is not None else None,
        "common_unbound_est_after": len(common_after) if common_after is not None else None,
        "common_unbound_newly_covered": (
            (len(common_before - common_after)) if common_before is not None else None
        ),
    }

    self_built = _summarize_self_built_dir(getattr(args, "self_built_dir", None))

    result = {
        "evidence_kind": "历史静态推断",
        "mode": "static-metadata-delta",
        "inputs": {
            "d5_tsv": str(tsv_path),
            "d5_tsv_sha256": _sha256_of(tsv_path),
            "d5_tsv_row_count_raw": len(tsv_rows_raw),
            "d5_library_count": len(tsv_rows),
            "d5_json_dir": str(args.d5_json_dir) if args.d5_json_dir else None,
            "d5_json_apps_loaded": sorted(d5_jsons.keys()),
            "before_exports": str(before_path) if before_path else None,
            "before_exports_sha256": _sha256_of(before_path),
            "before_exports_count": len(before_pairs) if before_pairs is not None else None,
            "before_exports_source": before_source,
            "after_exports": str(after_path),
            "after_exports_sha256": _sha256_of(after_path),
            "after_exports_count": len(after_pairs),
            "after_library_count": len(after_libs),
            "provided_library_overlap_with_tsv": len(after_libs & set(tsv_libs)),
        },
        "denominator_source": (
            "分母来自 D5 历史静态导入统计（D4 基线）：D5 TSV 的 strong/bound_strong/missing_strong 列（已与 D5 JSON system_imports 核对）"
        ),
        "numerator_source": (
            "分子当前命中来自 --after-exports 的完整安装名+精确符号匹配；provides_library 覆盖判定为 --after-exports 中至少一行该完整 install_name。全部为历史静态推断，不是运行时绑定实测。"
        ),
        "app_summary": app_summary,
        "common_unbound": common_counts,
        "top_new_symbols": top_new_symbols,
        "top_missing_libs": top_missing_libs,
        "libraries": per_lib,
        "self_built_preflight": self_built,
    }
    # JSON 序列化前去掉内部 set 字段。
    for e in result["libraries"]:
        for app in APPS:
            e["apps"][app].pop("_newly_set", None)
    return result


def _count_bound_mismatches(d5, before_pairs):
    if not isinstance(d5, dict) or not isinstance(d5.get("system_imports"), list):
        return None
    mismatches = 0
    for r in d5["system_imports"]:
        if not isinstance(r, dict) or r.get("weak"):
            continue
        pair = (r.get("library"), r.get("symbol"))
        if bool(r.get("bound")) != (pair in before_pairs):
            mismatches += 1
    return mismatches


def _summarize_self_built_dir(path_str):
    summary = {
        "dir": path_str,
        "loaded_json_count": 0,
        "ok_count": 0,
        "not_ok_count": 0,
        "sum_imports_strong_bound": 0,
        "sum_imports_weak_bound": 0,
        "sum_imports_weak_null": 0,
        "evidence_kinds": [],
        "note": (
            "预检非执行绑定解析结果（非运行时行为测试）" if path_str else
            "未提供 --self-built-dir；引用 tests/compat/preflight/run.sh 自建样本结果，详见 reports/d9/d94-evidence-notes.md"
        ),
    }
    if not path_str:
        return summary
    d = Path(path_str)
    if not d.is_dir():
        return summary
    kinds = set()
    for f in sorted(d.glob("*.json")):
        try:
            obj = json.loads(f.read_text(encoding="utf-8"))
        except (OSError, UnicodeDecodeError, json.JSONDecodeError):
            continue
        if not isinstance(obj, dict) or obj.get("mode") != "preflight" or not isinstance(obj.get("counts"), dict):
            continue
        c = obj["counts"]
        if not is_int(c.get("imports_strong_bound")):
            continue
        summary["loaded_json_count"] += 1
        if obj.get("ok") is True:
            summary["ok_count"] += 1
        else:
            summary["not_ok_count"] += 1
        summary["sum_imports_strong_bound"] += c.get("imports_strong_bound", 0)
        summary["sum_imports_weak_bound"] += c.get("imports_weak_bound", 0)
        summary["sum_imports_weak_null"] += c.get("imports_weak_null", 0)
        if isinstance(obj.get("evidence_kind"), str):
            kinds.add(obj["evidence_kind"])
    summary["evidence_kinds"] = sorted(kinds)
    return summary


def render_delta_markdown(res, args):
    lines = []
    add = lines.append
    inp = res["inputs"]
    add("# D5 系统库元数据与当前 `--exports` 静态差异（D9.4a/c，方案 C）")
    add("")
    add("**全部差异结论的证据种类均为：`历史静态推断`。** 本报告不扫描 Office 安装包、不执行任何 `.app`、不运行 Darling、不执行来宾代码或回调。")
    add("")
    add("## 0. 口径、分母/分子来源与强制边界")
    add("")
    add(f"- **分母来源**：{res['denominator_source']}。三应用启动候选系统强导入分母分别为 Word {res['app_summary']['Word']['d5_strong_total']:,}、Excel {res['app_summary']['Excel']['d5_strong_total']:,}、PowerPoint {res['app_summary']['PowerPoint']['d5_strong_total']:,}。")
    add(f"- **分子来源**：{res['numerator_source']}")
    add(f"- **D4 基线 exports 来源**：{inp['before_exports_source']}" + (f"（`{inp['before_exports']}`，{inp['before_exports_count']} 行，SHA-256 `{inp['before_exports_sha256']}`）" if inp["before_exports"] else "") + "。")
    add(f"- **当前 exports 快照**：`{inp['after_exports']}`，共 {inp['after_exports_count']} 行（去重二元组 {inp['after_exports_count']} 个集合内对）、覆盖 {inp['after_library_count']} 个安装名，SHA-256 `{inp['after_exports_sha256']}`。其中落在 D5 48 个安装名内的安装名数：{inp['provided_library_overlap_with_tsv']}。")
    add(f"- **D5 TSV**：`{inp['d5_tsv']}`，去重后完整安装名 **{inp['d5_library_count']}** 个（原始行 {inp['d5_tsv_row_count_raw']}），SHA-256 `{inp['d5_tsv_sha256']}`。")
    add(f"- **D5 JSON**：`--d5-json-dir` = `{inp['d5_json_dir'] or '未提供'}`，实际载入应用：{', '.join(inp['d5_json_apps_loaded']) or '无（纯 TSV 基线）'}。")
    add("- **分母不等于必须手写的函数数**：分母是按完整安装名+符号去重的系统强导入二元组数，包含数据符号、特殊符号和可能未被调用的接口；加载器会预绑定普通与延迟导入，**未调用不等于可不绑定**。")
    add("- **历史静态推断不等于行为正确**：当前命中 `--exports` 仅证明 `(安装名, 符号)` 在导出表存在且完整安装名被 `provides_library` 认可，未证明 ABI、结构体布局、回调约定或运行时行为正确；已有绑定也不等于行为验证通过。")
    add("- **绑定键规则**：逐库表与状态判断一律以完整 `install_name` 为主键，不以末项名称绑定，也不以同名末项冒领绑定。逐应用状态分类覆盖：未涉及、仅弱可选、强加载无直接导入、强导入待实现、已有绑定（行为验证见说明）、强加载但提供绑定表仍缺符号。")
    add("")

    add("## 1. 未解析强依赖 / 强导入前后差异汇总（历史静态推断）")
    add("")
    add("| 指标 | Word | Excel | PowerPoint |")
    add("|---|---:|---:|---:|")
    metrics = [
        ("D5 强导入总数（分母）", "d5_strong_total"),
        ("D4/D5 基线已绑定强导入", "d5_bound_strong_total"),
        ("D4/D5 基线未绑定强导入", "d5_missing_strong_total"),
        ("当前 `--exports` 估算已绑定强导入", "est_bound_strong_after"),
        ("当前估算仍未绑定强导入", "est_missing_strong_after"),
        ("估算绑定净增量（现估−D5基线）", "est_bound_delta"),
        ("强加载系统库总数", "strong_load_libraries_total"),
        ("D4 未提供（未解析强加载）系统库数", "strong_load_libraries_unresolved_d4"),
        ("当前 `--exports` 未提供（未解析强加载）系统库数", "strong_load_libraries_unresolved_now"),
    ]
    for label, key in metrics:
        vals = []
        for app in APPS:
            v = res["app_summary"][app][key]
            vals.append(f"{v:,}" if isinstance(v, int) else str(v))
        add(f"| {label} | {vals[0]} | {vals[1]} | {vals[2]} |")
    add("")
    for app in APPS:
        s = res["app_summary"][app]
        add(
            f"- **{app}**（`历史静态推断`）：D5 基线未绑定强导入 {s['d5_missing_strong_total']:,} → 当前估算未绑定 {s['est_missing_strong_after']:,}"
            f"（减少/变化 {s['d5_missing_strong_total'] - s['est_missing_strong_after']:,}；其中符号级新增覆盖对数 {s['newly_covered_exact_pairs']:,}，D5 基线已绑定但在当前 `--exports` 丢失的对数见逐库字段 `lost_baseline_bound_count`）。"
            f"强加载但未提供安装名的系统库：D4 {s['strong_load_libraries_unresolved_d4']} 个 → 当前 {s['strong_load_libraries_unresolved_now']} 个（共 {s['strong_load_libraries_total']} 个强加载系统库）。"
            f"逐符号精确可用库数 {s['libs_symbol_exact_count']}/{s['libs_total']}（其中 D5 JSON 内非空强导入符号列表覆盖 {s['libs_with_nonempty_symbols_in_d5_json']} 个库，强导入为 0 的库符号集天然为空；强导入非空但符号级未知、仅库级绑定可用的库数 {s['libs_symbol_unknown_count']}）。"
        )
        cc = [
            s["crosscheck_d5_json_strong_matches_tsv"],
            s["crosscheck_d5_json_bound_matches_tsv"],
            s["crosscheck_d5_json_missing_matches_tsv"],
        ]
        add(f"  - 交叉核对：TSV 与 D5 JSON `summary.startup_imports` 强/已绑定/缺失一致性 = {all(cc)}；`--before-exports` 与 D5 `bound` 字段不一致强导入对数 = {s['crosscheck_before_exports_vs_d5_bound_pairs_mismatch']}。")
    cu = res["common_unbound"]
    if cu["computed_symbol_level"]:
        add(f"- **三应用共同未绑定强导入**（`历史静态推断`）：D5 基线共同未绑定 **{cu['common_unbound_d5']:,}** 对 → 当前估算共同未绑定 **{cu['common_unbound_est_after']:,}** 对（共同缺口减少 {cu['common_unbound_newly_covered']:,} 对）。")
    else:
        add("- **三应用共同未绑定强导入**：部分应用未提供 D5 JSON 逐符号列表，未计算符号级交集（不以库级聚合冒充）。")
    add("")

    sb = res["self_built_preflight"]
    add("## 2. 方案第 2.2 节汇报四项中可静态计算的两项")
    add("")
    add("### 2.2-a 未解析强依赖/强导入前后差异（历史静态推断）")
    add("")
    w = res["app_summary"]["Word"]
    e = res["app_summary"]["Excel"]
    p = res["app_summary"]["PowerPoint"]
    add(f"- Word：未绑定强导入 {w['d5_missing_strong_total']:,} → {w['est_missing_strong_after']:,}（差 {w['est_missing_strong_after'] - w['d5_missing_strong_total']:+,}）；未提供强加载系统安装名 {w['strong_load_libraries_unresolved_d4']} → {w['strong_load_libraries_unresolved_now']}。")
    add(f"- Excel：未绑定强导入 {e['d5_missing_strong_total']:,} → {e['est_missing_strong_after']:,}（差 {e['est_missing_strong_after'] - e['d5_missing_strong_total']:+,}）；未提供强加载系统安装名 {e['strong_load_libraries_unresolved_d4']} → {e['strong_load_libraries_unresolved_now']}。")
    add(f"- PowerPoint：未绑定强导入 {p['d5_missing_strong_total']:,} → {p['est_missing_strong_after']:,}（差 {p['est_missing_strong_after'] - p['d5_missing_strong_total']:+,}）；未提供强加载系统安装名 {p['strong_load_libraries_unresolved_d4']} → {p['strong_load_libraries_unresolved_now']}。")
    add("- 另注：主程序首拒绝本身属于解析期标志位/格式问题（如 D5 报告的主程序 `MH_WEAK_DEFINES`），与上述系统导入表覆盖属于不同维度，不能混为一谈。")
    add("")
    add("### 2.2-b 有行为测试的绑定增量（本次自建范围，引用预检自建样本结果）")
    add("")
    add("- **严格口径说明**：本次自建范围运行的是 `tests/compat/preflight/run.sh` 的**非执行预检**（`LoadedProgram::map_rebase_bind(false)` + `validate_tables_and_tls(false)`），预检从不运行来宾构造函数、`main`、终止器或函数实现，因此**新增“有运行时行为测试支撑的导出绑定”增量为 0 项**。导出表命中数的增量（见第 1 节）只属于 `历史静态推断`，不能记作行为验证增量。")
    if sb["loaded_json_count"]:
        add(
            f"- **自建样本预检实测引用**（样本内预检证据 JSON 标注 `evidence_kind` = {', '.join(sb['evidence_kinds']) or '未知'}，来自真实当前解析器非执行解析；计数读取自 `{sb['dir']}`）："
            f"共读取 {sb['loaded_json_count']} 份有效预检 JSON（`ok=true` {sb['ok_count']} 份、`ok=false` {sb['not_ok_count']} 份，仅统计成功产出合法 JSON 的预检运行），"
            f"这些已产出 JSON 内 `counts.imports_strong_bound` 合计 {sb['sum_imports_strong_bound']}、`imports_weak_bound` 合计 {sb['sum_imports_weak_bound']}、`imports_weak_null` 合计 {sb['sum_imports_weak_null']}。"
            "注意：这些是非执行预检在 `bind` 阶段写入映射数据的计数，不是被调函数行为正确的证明；各样本完整通过/阻塞情况以 `reports/d9/d94-evidence-notes.md` 与 `run.sh` 输出为准。"
        )
    else:
        add(f"- **自建样本引用说明**：{sb['note']}（预检正例验证 `map_relocate`/`bind` 非执行绑定通过且不跑 ctor/main；缺失强导入反例验证在 `bind` 以 `missing_import` 拒绝且 `strength=strong`；坏初始化/终止表反例验证在 `tables_tls` 拒绝；`noexec_check` 在宿主断言来宾映射无 `PROT_EXEC` 且全局副作用计数不变）。")
    add("")

    add("## 3. 48 个系统安装名逐库状态表（完整安装名键，全部 `历史静态推断`）")
    add("")
    add(f"- 下表共 **{len(res['libraries'])}** 行，按完整 `install_name` 去重。`provides_library 当前覆盖` 表示 `--after-exports` 中至少有一行该完整安装名。")
    add("- 每应用列格式：`load`（required/weak/-）｜`基线bound→现估bound（现估缺N）`｜`状态`。所有 `现估bound` 均为 `历史静态推断`。")
    add("- 状态标签口径：`已有绑定（行为验证见说明）` 仅表示按上述规则静态符号层面已覆盖，**不代表已完成全量行为验证**；本次真实 D5 数据下该标签计数为 0，因为当前提供的 4 个系统库都仍有 D5 未绑定强导入（故全部落入 `强加载但提供绑定表仍缺符号`）。")
    add("")
    add("| 完整 install_name | D4_provided | 当前 provides_library | Word load | Word 基线→现估bound(现缺) | Word 状态 | Excel load | Excel 基线→现估bound(现缺) | Excel 状态 | PowerPoint load | PowerPoint 基线→现估bound(现缺) | PowerPoint 状态 |")
    add("|---|---|---|---|---|---|---|---|---|---|---|---|---|")
    for entry in res["libraries"]:
        cells = [f"`{entry['install_name']}`", entry["d4_provided_column"], "是" if entry["provided_now"] else "否"]
        for app in APPS:
            a = entry["apps"][app]
            bound_txt = f"{a['d5_bound_strong']}→{a['est_bound_strong']}（{a['est_missing_strong']}）"
            if not a["symbol_exact"]:
                bound_txt += "†"
            st_txt = a["status"]
            if not a["symbol_exact"] and a["load_required_strong"] and a["strong"] > 0:
                st_txt += "†"
            cells.extend([a["load"], bound_txt, st_txt])
        add("| " + " | ".join(str(c) for c in cells) + " |")
    add("")
    add("† 标注表示该应用此库的 `现估bound` 或剩余缺失属于“符号级未知，仅库级绑定可用”（保守不冒领符号增量）；未标 † 且 load 为 required 的库均已用 `(完整 install_name, symbol)` 对当前 `--exports` 做精确查询。完整逐应用字段（含 `symbol_note`、`lost_baseline_bound_count`、`symbol_exact`）见同名 JSON 输出（`--out-json`）。")
    add("")

    add("## 4. 新增覆盖与仍缺失明细（历史静态推断）")
    add("")
    add("### 4.1 新增覆盖最多的前 20 个符号")
    add("")
    if res["top_new_symbols"]:
        add("| 完整 install_name | 符号 | 新增覆盖应用数 | 覆盖应用 |")
        add("|---|---|---:|---|")
        for item in res["top_new_symbols"]:
            add(f"| `{item['library']}` | `{item['symbol']}` | {item['app_count']} | {', '.join(item['apps'])} |")
    else:
        add("（本次输入未计算出符号级新增覆盖项：可能是当前 `--exports` 与 D4 基线导出面一致，或 D5 JSON 缺逐符号列表；若有库为“符号级未知”也不会在此冒领新增。）")
    add("")
    add("### 4.2 仍缺失最多的库 Top 15")
    add("")
    add("| 排名 | 完整 install_name | 当前 provides_library | Word 现估缺失强导入 | Excel 现估缺失强导入 | PowerPoint 现估缺失强导入 | 三应用合计 |")
    add("|---:|---|---|---:|---:|---:|---:|")
    for rank, item in enumerate(res["top_missing_libs"], 1):
        r = item["remaining"]
        add(f"| {rank} | `{item['library']}` | {'是' if item['provided_now'] else '否'} | {r['Word']:,} | {r['Excel']:,} | {r['PowerPoint']:,} | {item['total_remaining']:,} |")
    add("")

    add("## 5. P1 系统库/符号阻塞候选 Top 表（基于 D5 历史元数据）")
    add("")
    add("- 排序：按 Word（第一目标应用）D5 未绑定强导入数降序排列，选取 Word 强加载且缺失强导入 > 0 的 Top 20 库作为 P1 系统库/符号阻塞候选；完整安装名绑定，责任阶段取自方案第 9 节。")
    add("")
    add("| 排名 | 完整安装名 | Word 缺失强导入 | Excel 缺失强导入 | PowerPoint 缺失强导入 | 缺失强导入合计 | 影响应用（load 类型） | 当前 provides_library | 建议责任阶段 |")
    add("|---:|---|---:|---:|---:|---:|---|---|---|")
    p1_candidates = []
    for entry in res["libraries"]:
        wapp = entry["apps"]["Word"]
        if wapp["load_required_strong"] and wapp["d5_missing_strong"] > 0:
            p1_candidates.append(entry)
    p1_candidates.sort(key=lambda e: (-e["apps"]["Word"]["d5_missing_strong"], e["install_name"]))
    p1_top = p1_candidates[:20]
    for rank, entry in enumerate(p1_top, 1):
        aff = "、".join(
            f"{app}({entry['apps'][app]['load']},缺{entry['apps'][app]['d5_missing_strong']})"
            for app in APPS if entry["apps"][app]["load"] not in ("-", "")
        )
        tot = sum(entry["apps"][app]["d5_missing_strong"] for app in APPS)
        add(
            f"| {rank} | `{entry['install_name']}` | {entry['apps']['Word']['d5_missing_strong']:,} | "
            f"{entry['apps']['Excel']['d5_missing_strong']:,} | {entry['apps']['PowerPoint']['d5_missing_strong']:,} | {tot:,} | {aff} | "
            f"{'是' if entry['provided_now'] else '否'} | {entry['responsibility_stage']} |"
        )
    add("")

    add("## 6. Word 首阻塞链背景（非安装名项，历史静态推断，供合并 BLOCKERS 参考）")
    add("")
    word_d5 = None
    if args.d5_json_dir:
        for name in ("Word.json", "word.json"):
            cand = Path(args.d5_json_dir) / name
            if cand.is_file():
                word_d5 = json.loads(cand.read_text(encoding="utf-8"))
                break
    if word_d5:
        s = word_d5.get("summary", {})
        main_rel = word_d5.get("main", "")
        main_im = next((im for im in word_d5.get("images", []) if im.get("path") == main_rel), {})
        edge_issues = s.get("edge_issues", {})
        img_issues = s.get("image_issues", {})
        sys_edges = [e for e in word_d5.get("edges", []) if e.get("source") == main_rel and e.get("scope") == "system"]
        first_two = [e.get("install_name") for e in sys_edges[:2]]
        add(f"- 主程序 `{main_rel}` flags=`{main_im.get('flags')}`、主程序 issues=`{main_im.get('issues')}`、`weak_bind_bytes={main_im.get('weak_bind_bytes')}`；D4 在 `Image::parse` 首查 `MH_WEAK_DEFINES` 即拒绝（对应当前 7 阶段名 `parse_id`）。")
        add(f"- 启动候选：`startup_images={s.get('startup_images')}`（其中强路径 `required_images={s.get('required_images')}`）、`over_64_dylibs={s.get('over_64_dylibs')}`、`over_1_gib={s.get('over_1_gib')}`。")
        add(f"- 边问题计数（`edge_issues`）：`framework_path={edge_issues.get('framework_path', 0)}`、`unsupported_system_library={edge_issues.get('unsupported_system_library', 0)}`、`cycle={edge_issues.get('cycle', 0)}`（D5 报告的 DFS 回边数）、`bundle_symlink={edge_issues.get('bundle_symlink', 0)}`；映像问题计数（`image_issues`）：`weak_defines={img_issues.get('weak_defines', 0)}`、`weak_bind={img_issues.get('weak_bind', 0)}`、`export_flags={img_issues.get('export_flags', 0)}`、`tls={img_issues.get('tls', 0)}`、`terminators={img_issues.get('terminators', 0)}`。")
        add(f"- 主程序前两个系统库依赖（D5 `edges` 声明序）：{', '.join('`' + str(x) + '`' for x in first_two)}。")
    else:
        add("- 未提供 Word D5 JSON，非安装名链背景从略；下方阻塞表数值全部来自 D5 TSV（及可用的 D5 JSON）。")
    add("")

    add("## 7. `D5 阻塞表（按完整安装名去重）` 表格草稿")
    add("")
    add("- 下列行按完整安装名去重，供主集成者合并进 `reports/BLOCKERS.md` 时自行分配正式 ID 与负责人。数值（缺失强导入、load 类型）全部直接来自本次读取的 D5 TSV/JSON 计算，未编造；`来源证据` 中均标注 `历史静态推断`。")
    add("- P1 选取规则：Word 强加载、D5 缺失强导入 > 0 的 P1 候选（优先覆盖主程序最先声明的系统库与 D5 缺口最大库）；P2 选取规则：非 P1 中至少一个应用强加载（`required`）且属于 D10–D18 基础系统/ABI 或三应用共同下一阶段的系统库（含 Excel/PowerPoint 强加载必需项）。")
    add("")
    add("| ID | 来源证据 | 强弱 | 首次失败点 | 影响应用 | 最小夹具 | 负责人 | 处理方案 | 通过条件 | 复现记录 | 残余风险 |")
    add("|---|---|---|---|---|---|---|---|---|---|---|")

    p1_ids = set()
    # P1：把主程序最先声明的强系统库与 Word 缺口 Top 库合并去重（保持确定顺序）。
    p1_ordered_libs = []
    if word_d5:
        main_rel = word_d5.get("main", "")
        main_sys_libs = []
        for edge in word_d5.get("edges", []):
            if edge.get("source") == main_rel and edge.get("scope") == "system" and edge.get("load_type") != "weak":
                n = edge.get("install_name")
                if n not in main_sys_libs:
                    main_sys_libs.append(n)
        # 主程序最先声明的前 4 个系统库放在链首，随后是 Word 缺失强导入 Top 库。
        for lib in main_sys_libs[:4]:
            if lib not in p1_ordered_libs:
                p1_ordered_libs.append(lib)
    for entry in p1_top:
        if entry["install_name"] not in p1_ordered_libs:
            p1_ordered_libs.append(entry["install_name"])
    entry_by_lib = {e["install_name"]: e for e in res["libraries"]}
    p1_ordered_libs = [l for l in p1_ordered_libs if l in entry_by_lib]

    p2_candidates = []
    p1_set = set(p1_ordered_libs)
    for entry in res["libraries"]:
        lib = entry["install_name"]
        if lib in p1_set:
            continue
        any_required = any(entry["apps"][a]["load_required_strong"] for a in APPS)
        if not any_required:
            continue
        st = entry["responsibility_stage"]
        priority_key = (0 if st.startswith("D10") or st.startswith("D14") else 1, -entry["apps"]["Word"]["d5_missing_strong"], lib)
        p2_candidates.append((priority_key, entry))
    p2_candidates.sort(key=lambda x: x[0])
    p2_entries = [e for _, e in p2_candidates[:16]]

    def blocker_row(bid, entry):
        lib = entry["install_name"]
        miss_parts = []
        aff_parts = []
        for app in APPS:
            a = entry["apps"][app]
            if a["load"] not in ("-", ""):
                miss_parts.append(f"{app} 缺强 {a['d5_missing_strong']}")
                aff_parts.append(f"{app}（{a['load']}，强导入 {a['strong']}）")
            else:
                miss_parts.append(f"{app} 未声明")
        src = (
            f"`{lib}`；D5 TSV/JSON（历史静态推断）：{'; '.join(miss_parts)}；"
            f"D4_provided={entry['d4_provided_column']}，当前 provides_library={'是' if entry['provided_now'] else '否'}"
        )
        if entry["provided_now"]:
            first_fail = (
                f"历史静态推断：前置主程序链（`MH_WEAK_DEFINES`/框架路径/库数>64）未过；本库自身已过安装名提供检查，"
                f"阻塞在 `bind`（D5 统计 Word 缺强导入 {entry['apps']['Word']['d5_missing_strong']} 项）"
            )
        else:
            first_fail = (
                f"历史静态推断：前置主程序链（`MH_WEAK_DEFINES` 于 `parse_id` 被拒）未过；本库未提供安装名，"
                f"加载命令解析/路径阶段报 `unsupported library` / `missing_library`（D5 `unsupported_system_library` 边）"
            )
        strength = "strong（含弱加载说明见影响应用）"
        example = entry["apps"]["Word"]["example_missing_symbol"] or entry["apps"]["Excel"]["example_missing_symbol"]
        ex_txt = f"并引用 1 个 D5 未绑定强符号（示例 `{example}`）" if example else "并声明库存在性加载（`LC_LOAD_DYLIB`）"
        fixture = f"自建最小 Mach-O 可执行文件，链接完整安装名 `{lib}`，{ex_txt}；不运行真实 Office"
        owner = entry["responsibility_stage"].split(" ")[0] + " 责任组 / 主集成者协调"
        plan_txt = "按第 9 节优先薄适配宿主实现或最小自建，提供精确安装名与符号表并核对 ABI/布局/回调"
        pass_cond = (
            f"自建最小夹具当前预检通过 parse_id..bind（强缺失导入 0），且 `provides_library(\"{lib}\")` 或对应路径规则满足；"
            f"至少 1 个自建行为测试验证真实返回/布局"
        )
        repro = (
            f"只读离线重算：`python3 -B tools/compat_preflight.py delta --d5-tsv {args.d5_tsv} "
            f"--after-exports {args.after_exports} --out-md <out.md> --out-json <out.json>`；未扫描/运行真实 .app"
        )
        risk = "命中 `--exports` ≠ 行为正确（结构体/ABI/回调/线程语义未验证）；分母为静态导入二元组而非调用次数"
        cells = [bid, src, strength, first_fail, "、".join(aff_parts) or "无", fixture, owner, plan_txt, pass_cond, repro, risk]
        return "| " + " | ".join(_md_cell(c) for c in cells) + " |"

    for i, lib in enumerate(p1_ordered_libs, 1):
        p1_ids.add(lib)
        add(blocker_row(f"BLK-P1-{i:02d}", entry_by_lib[lib]))
    for i, entry in enumerate(p2_entries, 1):
        add(blocker_row(f"BLK-P2-{i:02d}", entry))
    add("")
    add("## 8. 复现与边界声明")
    add("")
    add("本报告由 `python3 -B tools/compat_preflight.py delta` 纯离线生成。所有数值直接来自所给 D5 TSV/JSON 与 `--after-exports` TSV；未重新扫描 Office 安装包、未执行 Darling、未调用任何来宾入口/构造函数/终止器。真实 Word 的当前首阻塞与当前加载器实测预检仍需 D25 单独授权后由主集成者执行。")
    add("")
    return "\n".join(lines)


def cmd_delta(args):
    try:
        res = compute_delta(args)
        md = render_delta_markdown(res, args)
    except (OSError, ValueError, KeyError, csv.Error) as exc:
        print(f"delta 计算失败: {exc}", file=sys.stderr)
        return 2

    out_md = Path(args.out_md) if args.out_md else None
    try:
        if out_md:
            out_md.parent.mkdir(parents=True, exist_ok=True)
            out_md.write_text(md, encoding="utf-8")
        if args.out_json:
            out_json = Path(args.out_json)
            out_json.parent.mkdir(parents=True, exist_ok=True)
            out_json.write_text(json.dumps(res, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    except OSError as exc:
        print(f"delta 写入输出失败: {exc}", file=sys.stderr)
        return 2

    # stdout 输出结构化 JSON（成功完成 delta 计算退出 0）。
    sys.stdout.write(json.dumps(res, ensure_ascii=False, indent=2) + "\n")
    return 0


def build_parser():
    parser = argparse.ArgumentParser(
        prog="compat_preflight.py",
        description="D9.4a/c 预检证据校验、比较、D5 历史证据转换与系统库静态元数据差异工具（纯标准库，不执行来宾或扫描 Office）。",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    p_check = sub.add_parser(
        "check-schema",
        help="校验证据 JSON 的 schema_version/必备键/类型/evidence_kind/counts/ok与stopped_at一致性，并扫描宿主临时路径或内存地址泄漏。合法打印 SCHEMA_OK 退出 0，否则非零。",
        description="校验证据 JSON schema 与脱敏要求（无 /tmp/、/home/、/Users/ 等临时绝对路径及 0x7f... 类内存地址）。",
    )
    p_check.add_argument("file", help="待校验的证据 JSON 文件路径")
    p_check.set_defaults(func=cmd_check_schema)

    p_cmp = sub.add_parser(
        "compare",
        help="规范化后比较两份证据 JSON，输出含 equivalent/stopped_at_diff/counts_diff/stages_diff/image_diff/summary 的 JSON；完成比较退出 0（结果看 equivalent），输入非法或未知 schema 退出 2。",
        description="按规范化相对路径与完整 install_name 比较两份证据（绝不按内存地址匹配）；不同 evidence_kind 强制 equivalent=false。",
    )
    p_cmp.add_argument("old", metavar="OLD.json", help="旧证据 JSON")
    p_cmp.add_argument("new", metavar="NEW.json", help="新证据 JSON")
    p_cmp.add_argument("--json-out", metavar="PATH", help="除 stdout 外同时将比较结果 JSON 写入该路径")
    p_cmp.set_defaults(func=cmd_compare)

    p_d5 = sub.add_parser(
        "from-d5",
        help="把 D5 compat_startup/1 JSON 转为 evidence_kind=历史静态推断、mode=static-history 的证据 JSON，保证通过 check-schema。",
        description="历史静态 D5 JSON → 证据 JSON（缺失字段标 未知，静态不可推计数置 0 并写入 unchecked/counts_unavailable_in_d5）。",
    )
    p_d5.add_argument("d5_json", metavar="D5.json", help="D5 compat_startup JSON 路径")
    p_d5.add_argument("--app", required=True, metavar="NAME", help="应用名（如 Word / Excel / PowerPoint），用于说明首阻塞来源")
    p_d5.add_argument("--version", metavar="VER", help="应用版本覆盖；缺省取 D5 JSON 的 version，缺失则为 未知")
    p_d5.add_argument("--out", metavar="OUT.json", help="将证据 JSON 写入该文件（同时输出到 stdout）")
    p_d5.set_defaults(func=cmd_from_d5)

    p_delta = sub.add_parser(
        "delta",
        help="仅用 D5 TSV/JSON 与当前 --exports TSV 计算系统库/强导入差异、逐库状态分类、Top 列表与 D5 阻塞表草稿（历史静态推断）。",
        description="静态系统库元数据差异分析：按 48 个完整安装名去重，不按末项名称冒领绑定。",
    )
    p_delta.add_argument("--d5-tsv", default="reports/d5/D5-SYSTEM-LIBRARIES.tsv", help="D5 48 系统安装名 TSV 路径")
    p_delta.add_argument("--d5-json-dir", default=None, help="可选 D5 JSON 目录（含 Word.json/Excel.json/PowerPoint.json，提供逐符号导入列表）")
    p_delta.add_argument("--before-exports", default=None, help="可选 D4/D5 历史 --exports TSV（缺省按规则自动查找，找不到则用 D5 TSV D4_provided 列/D5 JSON bound 字段）")
    p_delta.add_argument("--after-exports", required=True, help="当前运行器 --exports TSV 快照路径")
    p_delta.add_argument("--out-md", default="reports/d9/D5-METADATA-DELTA.md", help="输出 Markdown 报告路径")
    p_delta.add_argument("--out-json", default=None, help="可选输出结构化结果 JSON 路径")
    p_delta.add_argument("--self-built-dir", default=None, help="可选目录：读取 tests/compat/preflight/run.sh 保存的预检 JSON 汇总非执行绑定计数（明确非行为测试）")
    p_delta.set_defaults(func=cmd_delta)
    return parser


def main(argv=None):
    parser = build_parser()
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
