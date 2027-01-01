#!/usr/bin/env python3
"""Static source evidence for libobjc2 provenance, Apple objc4 dependencies, and dyld ObjC init order."""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import DYLD_UPSTREAM, OBJC4_UPSTREAM, REPO, run_build  # noqa: E402

LIBOBJC2 = REPO / "upstream/darling/src/external/cctools-port/cctools/libobjc2"


def find_all_lines(path: Path, needle: str, max_hits: int = 20) -> list[dict]:
    hits = []
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    for i, line in enumerate(lines, 1):
        if needle in line:
            hits.append({"file": str(path.relative_to(REPO)) if str(path).startswith(str(REPO)) else str(path),
                         "line": i, "text": line.strip()[:160]})
            if len(hits) >= max_hits:
                break
    return hits


def snippet(path: Path, lineno: int, before: int = 2, after: int = 6) -> list[dict]:
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    out = []
    for n in range(max(1, lineno - before), min(len(lines), lineno + after) + 1):
        out.append({"line": n, "text": lines[n - 1].rstrip()})
    return out


def scan_tree(root: Path, suffixes: tuple[str, ...], patterns: list[str]) -> dict:
    files = []
    for p in sorted(root.rglob("*")):
        if p.is_file() and p.suffix in suffixes and ".git" not in p.parts:
            files.append(p)
    result = {}
    for pat in patterns:
        count = 0
        samples = []
        for f in files:
            for i, line in enumerate(f.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                if pat in line:
                    count += 1
                    if len(samples) < 5:
                        samples.append(f"{f.relative_to(root)}:{i}: {line.strip()[:130]}")
        result[pat] = {"count": count, "samples": samples}
    return {"scanned_files": len(files), "patterns": result}


def analyze() -> dict:
    darling = REPO / "upstream/darling"
    git_ls_tree = run_build(["git", "-C", str(darling), "ls-tree", "HEAD",
                             "src/external/cctools-port", "src/external/objc4"], timeout=20)
    git_head = run_build(["git", "-C", str(darling), "log", "-1", "--format=%H %s"], timeout=20)
    git_sub = run_build(["git", "-C", str(darling), "submodule", "status",
                         "src/external/cctools-port", "src/external/objc4"], timeout=20)

    l2_cmake = (LIBOBJC2 / "CMakeLists.txt").read_text(encoding="utf-8", errors="replace")
    l2_copyright = (LIBOBJC2 / "COPYING").read_text(encoding="utf-8", errors="replace")
    l2_announce17 = (LIBOBJC2 / "ANNOUNCE.1.7").read_text(encoding="utf-8", errors="replace").splitlines()[:2]
    l2_files = list(LIBOBJC2.glob("*.[cmh]"))
    ffi_h_refs = [str(f.name) for f in l2_files if "ffi.h" in f.read_text(encoding="utf-8", errors="replace")]

    libobjc2_meta = {
        "announce_1_7_header": l2_announce17,
        "cmake_libobjc_VERSION_4_6": "set(libobjc_VERSION 4.6)" in l2_cmake,
        "cpack_version_1_7_0": all(s in l2_cmake for s in [
            "set(CPACK_PACKAGE_VERSION_MAJOR \"1\")",
            "set(CPACK_PACKAGE_VERSION_MINOR \"7\")",
            "set(CPACK_PACKAGE_VERSION_PATCH \"0\")",
        ]),
        "license_file": str(LIBOBJC2 / "COPYING"),
        "license_excerpt": l2_copyright[:700],
        "license_is_MIT": "Permission is hereby granted, free of charge" in l2_copyright,
        "cmake_minimum_required_line": next((l.strip() for l in l2_cmake.splitlines() if l.startswith("cmake_minimum_required")), ""),
        "libffi_needed": len(ffi_h_refs) > 0 or "ffi.h" in l2_cmake,
        "ffi_h_include_files": ffi_h_refs,
        "cmake_ffi_option_or_find": [l.strip() for l in l2_cmake.splitlines() if "FFI" in l.upper()],
        "dir_Test_present_in_vendored_tree": (LIBOBJC2 / "Test").is_dir(),
        "dir_CMake_present_in_vendored_tree": (LIBOBJC2 / "CMake").is_dir(),
        "exports___objc_exec_class": "void __objc_exec_class" in (LIBOBJC2 / "loader.c").read_text(encoding="utf-8"),
        "exports___objc_load": "__objc_load" in (LIBOBJC2 / "loader.c").read_text(encoding="utf-8"),
        "module_abi8_assert_line": find_all_lines(LIBOBJC2 / "loader.c", "assert(objc_check_abi_version"),
        "clang_gnustep17_cflag_line": find_all_lines(LIBOBJC2 / "CMakeLists.txt", "-fobjc-runtime=gnustep-1.7"),
        "lang_c_compile_property_line": find_all_lines(LIBOBJC2 / "CMakeLists.txt", "PROPERTIES LANGUAGE C"),
        "git_upstream_darling_head": git_head["stdout"].strip(),
        "git_submodule_ls_tree": git_ls_tree["stdout"].strip(),
        "git_submodule_status": git_sub["stdout"].strip(),
        "local_copies_license_files": [p.name for p in LIBOBJC2.iterdir() if p.name.startswith("ANNOUNCE.1.")][-5:],
    }

    apsl = (OBJC4_UPSTREAM / "APPLE_LICENSE").read_text(encoding="utf-8", errors="replace")
    apsl_lines = apsl.splitlines()
    section_headings = [
        {"line": i, "text": l.strip()[:90]} for i, l in enumerate(apsl_lines, 1)
        if __import__("re").match(r"^\d+\.\d*\s+[A-Z]", l)
    ]

    msg_x86_64 = OBJC4_UPSTREAM / "runtime/Messengers.subproj/objc-msg-x86_64.S"
    patterns = [
        "vm_allocate", "mach_port_", "mach_msg(", "mach_thread_self",
        "pthread_mach_thread_np", "thread_get_state", "dyld_", "_dyld_",
        "vm_protect", "os_unfair_lock", "OSAtomic",
    ]
    objc4_scan = scan_tree(OBJC4_UPSTREAM / "runtime", (".m", ".mm", ".c", ".h", ".S"), patterns)
    include_scan = scan_tree(OBJC4_UPSTREAM / "runtime", (".m", ".mm", ".c", ".h", ".S"),
                             ["#include <mach/", "#include <os/", "#include <libkern/", "#include <Block"])

    rt_cmake = OBJC4_UPSTREAM / "runtime/CMakeLists.txt"
    rt_cmake_lines = []
    if rt_cmake.is_file():
        rt_cmake_lines = [
            {"line": i, "text": l.strip()[:140]}
            for i, l in enumerate(rt_cmake.read_text(encoding="utf-8", errors="replace").splitlines(), 1)
            if any(k in l for k in ("link", "LINK", "flags", "FLAGS", "dyld", "mach", "framework", "target_link"))
        ][:30]

    objc_runtime_new = OBJC4_UPSTREAM / "runtime/objc-runtime-new.mm"
    map_lines = find_all_lines(objc_runtime_new, "map_images(")
    load_lines = find_all_lines(objc_runtime_new, "load_images(")
    map_entry = None
    for h in map_lines:
        if h["line"] > 3000:
            map_entry = {"line": h["line"], "snippet": snippet(objc_runtime_new, h["line"], before=1, after=6)}
            break

    objc4_info = {
        "apple_license_version": apsl_lines[1].strip() if len(apsl_lines) > 1 else apsl_lines[0].strip(),
        "apple_license_section_headings": section_headings,
        "apple_license_2_3_snippet": snippet(OBJC4_UPSTREAM / "APPLE_LICENSE", 124, before=0, after=7),
        "apple_license_4_snippet": snippet(OBJC4_UPSTREAM / "APPLE_LICENSE", 157, before=0, after=5),
        "expected_prompt_asm_path_runtime_objc_msg_x86_64_s": str(OBJC4_UPSTREAM / "runtime/objc-msg.x86-64.s"),
        "expected_prompt_asm_path_exists": (OBJC4_UPSTREAM / "runtime/objc-msg.x86-64.s").exists(),
        "actual_x86_64_msg_asm_path": str(msg_x86_64.relative_to(REPO)),
        "actual_x86_64_msg_asm_exists": msg_x86_64.exists(),
        "actual_x86_64_msg_asm_lines": len(msg_x86_64.read_text(encoding="utf-8").splitlines()) if msg_x86_64.exists() else 0,
        "mach_and_os_include_scan": include_scan,
        "mach_vm_dyld_thread_pattern_scan": objc4_scan,
        "runtime_cmakelists_flags_samples": rt_cmake_lines,
        "map_images_def": map_entry,
        "load_images_hits": load_lines,
    }

    d2 = DYLD_UPSTREAM / "dyld2.cpp"
    il = DYLD_UPSTREAM / "ImageLoader.cpp"
    ilm = DYLD_UPSTREAM / "ImageLoaderMachO.cpp"

    # Find recursiveInitialization's exact lines in ImageLoader.cpp
    il_text = il.read_text(encoding="utf-8").splitlines()
    ri_start = next(i + 1 for i, l in enumerate(il_text) if l.startswith("void ImageLoader::recursiveInitialization("))
    ri_dep_line = next(n for n in range(ri_start, ri_start + 60)
                       if "context.notifySingle(dyld_image_state_dependents_initialized" in il_text[n - 1])
    ri_doinit_line = next(n for n in range(ri_dep_line, ri_dep_line + 10)
                          if "this->doInitialization(context)" in il_text[n - 1])

    map_call_hits = find_all_lines(d2, "(*sNotifyObjCMapped)")
    map_call_line = map_call_hits[0]["line"]
    notify_init_hits = [h for h in find_all_lines(d2, "(*sNotifyObjCInit)") if h["line"] > 1200 and h["line"] < 1400]
    notify_init_line = notify_init_hits[0]["line"]
    ilm_lines = ilm.read_text(encoding="utf-8").splitlines()
    doinit_line = next(i + 1 for i, l in enumerate(ilm_lines) if "ImageLoaderMachO::doInitialization(" in l)
    modinit_start = next(i + 1 for i, l in enumerate(ilm_lines)
                         if l.startswith("void ImageLoaderMachO::doModInitFunctions("))
    modinit_smod_line = next(n for n in range(modinit_start, modinit_start + 45)
                             if "S_MOD_INIT_FUNC_POINTERS" in ilm_lines[n - 1])

    dyld_evidence = {
        "map_images_at_bound": {
            "call_line": map_call_line,
            "snippet": snippet(d2, map_call_line, before=42, after=10),
            "rewrite_comment_hits": find_all_lines(d2, "map_images rewrites selrefs"),
        },
        "recursive_initialization_order": {
            "file": str(il.relative_to(REPO)),
            "notify_dependents_initialized_line": ri_dep_line,
            "do_initialization_call_line": ri_doinit_line,
            "snippet": [{"line": n, "text": il_text[n - 1].rstrip()} for n in range(ri_dep_line - 3, ri_doinit_line + 4)],
        },
        "load_images_init_notify": {
            "call_line": notify_init_line,
            "snippet": snippet(d2, notify_init_line, before=3, after=3),
        },
        "doInitialization_mod_init": {
            "file": str(ilm.relative_to(REPO)),
            "doInitialization_snippet": snippet(ilm, doinit_line, before=0, after=7),
            "mod_init_S_MOD_INIT_line": modinit_smod_line,
            "mod_init_loop_snippet": snippet(ilm, modinit_smod_line + 6, before=6, after=10),
        },
        "runtime_initializers_first": {
            "libobjc_first_lines": find_all_lines(d2, "runInitializersOf(\"/usr/lib/libobjc.A.dylib\""),
        },
        "independent_layer_current_behavior": {
            "loader_cpp_S_MOD_INIT_hits": find_all_lines(REPO / "compat/loader.cpp", "S_MOD_INIT_FUNC_POINTERS"),
            "loader_cpp_run_initializers_hits": find_all_lines(REPO / "compat/loader.cpp", "LoadedProgram::run_initializers"),
            "loader_cpp_direct_init_call": find_all_lines(REPO / "compat/loader.cpp", "init(argc, argv, envp, apple);"),
            "macho_run_call_hits": find_all_lines(REPO / "compat/macho_run.cpp", "run_initializers("),
            "compat_map_images_mentions": sum(
                "map_images" in p.read_text(encoding="utf-8", errors="replace")
                for p in (REPO / "compat").glob("*.cpp")
            ),
        },
    }

    return {
        "libobjc2": libobjc2_meta,
        "objc4": objc4_info,
        "dyld_init_order": dyld_evidence,
    }
