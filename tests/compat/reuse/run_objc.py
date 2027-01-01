#!/usr/bin/env python3
"""D9.5 Objective-C message send, object destruction, and libobjc2/Apple ABI experiments."""
from __future__ import annotations

import argparse
import shutil
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import (  # noqa: E402
    LIBOBJC2_UPSTREAM, OutputContext, REPO, parse_kv, run_build,
    run_experiment, write_json,
)
import objc4_dyld_analysis  # noqa: E402

THIS_DIR = Path(__file__).resolve().parent
MACHO_LD_FLAGS = [
    "-flavor", "darwin", "-arch", "x86_64",
    "-platform_version", "macos", "10.15", "10.15",
    "-undefined", "dynamic_lookup",
]


def nm_list(obj: Path, undefined_only: bool = False) -> list[str]:
    cmd = ["llvm-nm", obj]
    if undefined_only:
        cmd.insert(1, "-u")
    r = run_build(cmd, timeout=30)
    syms = []
    for line in r["stdout"].splitlines():
        parts = line.split()
        if parts:
            syms.append(parts[-1])
    return syms


def section_names(obj: Path) -> list[str]:
    return list(section_sizes(obj).keys())


def section_sizes(obj: Path) -> dict[str, int]:
    r = run_build(["llvm-objdump", "-h", str(obj)], timeout=30)
    out: dict[str, int] = {}
    for line in r["stdout"].splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[0].isdigit() and parts[1] != "00000000":
            try:
                out[parts[1]] = int(parts[2], 16)
            except ValueError:
                pass
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None, help="Output directory for builds and JSON report")
    args = ap.parse_args()

    failures: list[str] = []
    with OutputContext(args.out, "d95-objc") as out_dir:
        build = out_dir / "build"
        obj_out = out_dir / "macho-two-libs"
        build_tmp = out_dir / "build-tmp"
        for d in (build, obj_out, build_tmp):
            d.mkdir(parents=True, exist_ok=True)
        benv = {"TMPDIR": str(build_tmp)}

        def b(argv, timeout=120):
            return run_build([str(x) for x in argv], timeout=timeout, env=benv)

        # 1. GNU libobjc system library facts
        nm_gnu = b(["nm", "-D", "/usr/lib/libobjc.so.4"])["stdout"]
        gnu_msgsend_lines = [l.strip() for l in nm_gnu.splitlines()
                             if l.split() and l.split()[-1].split("@")[0] in
                             ("objc_msgSend", "objc_msg_lookup", "objc_msg_lookup_super", "__objc_exec_class")]
        has_msgsend_gnu = any(l.split()[-1] == "objc_msgSend" for l in gnu_msgsend_lines)
        has_lookup_gnu = any(l.split()[-1] == "objc_msg_lookup" for l in gnu_msgsend_lines)
        gcc_inc = b(["gcc", "-print-file-name=include"])["stdout"].strip()
        gnu_headers = {
            "gcc_include_dir": gcc_inc,
            "gcc_include_objc_objc_h_exists": (Path(gcc_inc) / "objc/objc.h").is_file(),
            "usr_include_objc_objc_h_exists": Path("/usr/include/objc/objc.h").is_file(),
        }
        if has_msgsend_gnu or not has_lookup_gnu:
            failures.append("system libobjc dispatch symbol expectation violated")

        # 2. Same ObjC source under three runtime/target settings
        msg_fixture = THIS_DIR / "msg_abi_fixture.m"
        variants = {
            "macho_apple": ["-target", "x86_64-apple-macos10.15", "-fobjc-runtime=macosx-10.15"],
            "elf_apple": ["-target", "x86_64-pc-linux-gnu", "-fobjc-runtime=macosx-10.15"],
            "elf_gnu": ["-target", "x86_64-pc-linux-gnu", "-fobjc-runtime=gcc"],
        }
        msg_cmp = {}
        for key, flags in variants.items():
            o = build / f"msg_{key}.o"
            r = b(["clang", "-O1", *flags, "-Wno-objc-root-class", "-c", str(msg_fixture), "-o", str(o)])
            if r["returncode"] != 0:
                failures.append(f"compile msg fixture {key} failed: {r['stderr']}")
            msg_cmp[key] = {
                "compile_rc": r["returncode"],
                "compile_stderr_tail": r["stderr"][-600:],
                "undefined_symbols": nm_list(o, True),
                "all_symbols": nm_list(o, False),
                "sections": section_names(o),
            }
        if "_objc_msgSend" not in msg_cmp["macho_apple"]["undefined_symbols"] or "objc_msg_lookup" in msg_cmp["macho_apple"]["undefined_symbols"]:
            failures.append("Mach-O Apple ABI did not reference _objc_msgSend as expected")
        if "objc_msg_lookup" not in msg_cmp["elf_gnu"]["undefined_symbols"] or "objc_msgSend" in msg_cmp["elf_gnu"]["undefined_symbols"]:
            failures.append("ELF GNU ABI did not reference objc_msg_lookup as expected")

        # Host GNU runtime executable test
        gnu_exe = build / "gnu_host_run"
        gnu_link = b(["clang", "-O1", "-fobjc-runtime=gcc", "-Wno-objc-root-class",
                      str(THIS_DIR / "gnu_host_run.m"), "/usr/lib/libobjc.so.4", "-o", str(gnu_exe)])
        gnu_run = None
        gnu_kv = {}
        gnu_ldd = ""
        if gnu_link["returncode"] == 0:
            gnu_ldd = b(["ldd", str(gnu_exe)])["stdout"]
            gnu_run = run_experiment([str(gnu_exe)], out_dir=out_dir, timeout=10.0)
            gnu_kv = parse_kv(gnu_run["stdout"])
        else:
            failures.append(f"gnu_host_run link failed: {gnu_link['stderr']}")
        (out_dir / "gnu_host_run.log").write_text(
            (gnu_run["stdout"] + "\n[STDERR]\n" + gnu_run["stderr"]) if gnu_run else gnu_link["stderr"],
            encoding="utf-8")
        if not gnu_run or gnu_run["returncode"] != 0 or gnu_kv.get("gnu_dealloc_count") != "1":
            failures.append(f"GNU host ObjC runtime run failed: {gnu_run}")

        # 3. Two Mach-O libraries: classes, metaclasses, selectors, category, protocol, constant strings, cross refs
        libA_o, libB_o = obj_out / "libA.o", obj_out / "libB.o"
        libA_dy = obj_out / "libA.dylib"
        libB_dy = obj_out / "libB.dylib"
        cA = b(["clang", "-target", "x86_64-apple-macos10.15", "-fobjc-runtime=macosx-10.15", "-O1",
                "-Wno-objc-root-class", "-c", str(THIS_DIR / "objc_lib_a.m"), "-o", str(libA_o)])
        cB = b(["clang", "-target", "x86_64-apple-macos10.15", "-fobjc-runtime=macosx-10.15", "-O1",
                "-c", str(THIS_DIR / "objc_lib_b.m"), "-o", str(libB_o)])
        lA = b(["ld64.lld", *MACHO_LD_FLAGS, "-dylib", "-install_name", "/selftest/libA.dylib", str(libA_o), "-o", str(libA_dy)])
        lB = b(["ld64.lld", *MACHO_LD_FLAGS, "-dylib", "-install_name", "/selftest/libB.dylib",
                str(libB_o), str(libA_dy), "-o", str(libB_dy)]) if lA["returncode"] == 0 else {"returncode": -1, "stderr": "libA link failed"}
        hdrA = b(["llvm-objdump", "-p", str(libA_dy)])["stdout"] if libA_dy.exists() else ""
        hdrB = b(["llvm-objdump", "-p", str(libB_dy)])["stdout"] if libB_dy.exists() else ""
        symsA = nm_list(libA_dy) if libA_dy.exists() else []
        symsB = nm_list(libB_dy) if libB_dy.exists() else []
        uB = nm_list(libB_dy, True) if libB_dy.exists() else []
        sizesA = section_sizes(libA_dy) if libA_dy.exists() else {}
        sizesB = section_sizes(libB_dy) if libB_dy.exists() else {}
        secsA, secsB = list(sizesA.keys()), list(sizesB.keys())

        dlopen_c = b(["clang", "-O1", str(THIS_DIR / "dlopen_probe.c"), "-ldl", "-o", str(build / "dlopen_probe")])
        dlopen_res = run_experiment([str(build / "dlopen_probe"), str(libA_dy)], out_dir=out_dir, timeout=5.0) if libA_dy.exists() else None
        dlopen_kv = parse_kv(dlopen_res["stdout"]) if dlopen_res else {}

        two_libs_checks = {
            "compiles_rc": [cA["returncode"], cB["returncode"]],
            "links_rc": [lA["returncode"], lB["returncode"]],
            "libA_defined_OBJC_CLASS_D9RootA": "_OBJC_CLASS_$_D9RootA" in symsA,
            "libA_defined_OBJC_METACLASS_D9RootA": "_OBJC_METACLASS_$_D9RootA" in symsA,
            "libA_protocol_symbol": any("D9LibProto" in s for s in symsA),
            "libA_category_info": any("Category" in s for s in symsA) or any("catlist" in s for s in secsA),
            "libA_sections": secsA,
            "libB_sections": secsB,
            "libB_undefined_symbols": uB,
            "libB_refs_objc_msgSend": "_objc_msgSend" in uB,
            "libB_refs_class_from_A": any("D9RootA" in s for s in uB) or any("D9RootA" in s for s in symsB),
            "libB_refs_ivar_offset_from_A": any("OBJC_IVAR_$_D9RootA" in s for s in uB),
            "libB_classlist_and_selrefs_present": all(s in secsB for s in ("__objc_classlist", "__objc_selrefs")),
            "libA_catlist_size": sizesA.get("__objc_catlist", 0),
            "libA_protolist_size": sizesA.get("__objc_protolist", 0),
            "libA_cfstring_size": sizesA.get("__cfstring", 0),
            "libA_has_catlist_or_protlist": (sizesA.get("__objc_catlist", 0) > 0 or sizesA.get("__objc_protolist", 0) > 0),
            "libA_has_nonempty_protolist": sizesA.get("__objc_protolist", 0) > 0,
            "libA_has_cfstring_or_cstring": ("__cfstring" in secsA or "__cstring" in secsA),
            "libB_load_commands_mentions_libA": "/selftest/libA.dylib" in hdrB or "libA.dylib" in hdrB,
            "libB_load_dylib_excerpt": [l for l in hdrB.splitlines() if "cmd " in l or "name " in l][:40],
            "dlopen_macho_on_linux": {
                "run": dlopen_res, "kv": dlopen_kv,
            },
        }
        if not (all(rc == 0 for rc in two_libs_checks["compiles_rc"] + two_libs_checks["links_rc"])
                and two_libs_checks["libB_refs_objc_msgSend"]
                and two_libs_checks["libB_refs_class_from_A"]
                and two_libs_checks["libB_load_commands_mentions_libA"]
                and dlopen_kv.get("dlopen_handle_nonnull") == "0"):
            failures.append(f"two Mach-O libraries structural check failed: {two_libs_checks}")

        # 4. libobjc2 build out-of-source from copied source tree
        l2_src = out_dir / "libobjc2-src"
        l2_build = out_dir / "libobjc2-build"
        if l2_src.exists():
            shutil.rmtree(l2_src)
        shutil.copytree(LIBOBJC2_UPSTREAM, l2_src, ignore=shutil.ignore_patterns(".git"))
        # Also mirror exact source copy at logs/agent-D/libobjc2-src as specified in the task prompt
        mirror_src = REPO / "logs/agent-D/libobjc2-src"
        if l2_src.resolve() != mirror_src.resolve():
            if mirror_src.exists():
                shutil.rmtree(mirror_src)
            shutil.copytree(LIBOBJC2_UPSTREAM, mirror_src, ignore=shutil.ignore_patterns(".git"))

        l2_lib = l2_build / "libobjc.so.4.6"
        l2_lib_built = False
        if l2_build.exists():
            shutil.rmtree(l2_build)
        l2_cmake_cmd = [
            "cmake", "-S", str(l2_src), "-B", str(l2_build), "-G", "Unix Makefiles",
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++",
            "-DCMAKE_POLICY_VERSION_MINIMUM=3.5", "-DLLVM_OPTS=OFF", "-DTESTS=OFF", "-DENABLE_OBJCXX=OFF",
        ]
        l2_cmake = b(l2_cmake_cmd, timeout=120)
        l2_make = b(["make", "-C", str(l2_build), "-j2"], timeout=300) if l2_cmake["returncode"] == 0 else {"returncode": -1, "stdout": "", "stderr": "skipped due to cmake failure"}
        (out_dir / "libobjc2-cmake.log").write_text(l2_cmake["stdout"] + "\n[STDERR]\n" + l2_cmake["stderr"], encoding="utf-8")
        (out_dir / "libobjc2-make.log").write_text(l2_make["stdout"] + "\n[STDERR]\n" + l2_make["stderr"], encoding="utf-8")
        l2_lib_built = l2_make["returncode"] == 0 and l2_lib.exists()

        l2_results = {
            "cmake_rc": l2_cmake["returncode"],
            "make_j2_rc": l2_make["returncode"],
            "libobjc_so_4_6_exists": l2_lib.exists(),
            "libobjc2_flags_required": [
                "-DCMAKE_POLICY_VERSION_MINIMUM=3.5 (CMake 4.5.2 rejects cmake_minimum_required(VERSION 2.8))",
                "-DTESTS=OFF (cctools vendored snapshot lacks Test/ directory)",
                "-DENABLE_OBJCXX=OFF (cctools vendored snapshot lacks CMake/ try_compile helper dir)",
                "-DLLVM_OPTS=OFF (libobjc2 disables LLVM opts for LLVM 23 automatically)",
            ],
        }
        if not l2_lib_built:
            failures.append(f"libobjc2 build failed: cmake={l2_cmake['returncode']} make={l2_make['returncode']}")
        else:
            l2_soname = [l.strip() for l in b(["readelf", "-d", str(l2_lib)])["stdout"].splitlines() if "SONAME" in l]
            l2_dyn_syms = b(["nm", "-D", str(l2_lib)])["stdout"]
            l2_exports = {
                "soname": l2_soname,
                "has_objc_msgSend_T": any(l.split()[-1] == "objc_msgSend" and l.split()[-2] == "T" for l in l2_dyn_syms.splitlines() if len(l.split()) >= 2),
                "has___objc_exec_class_T": any(l.split()[-1] == "__objc_exec_class" for l in l2_dyn_syms.splitlines() if len(l.split()) >= 2),
                "has___objc_load": any(l.split()[-1] == "__objc_load" for l in l2_dyn_syms.splitlines() if len(l.split()) >= 2),
                "has_objc_empty_cache": "empty_cache" in l2_dyn_syms,
            }
            l2_results["exports"] = l2_exports

            # (a1) gnustep-1.7 native ABI message send + object destruction
            gs_o = build / "l2_gnustep17.o"
            gs_exe = build / "l2_gnustep17"
            c_gs = b(["clang", "-O1", "-fobjc-runtime=gnustep-1.7", "-Wno-objc-root-class",
                      f"-I{l2_src}", "-c", str(THIS_DIR / "libobjc2_gnustep_test.m"), "-o", str(gs_o)])
            l_gs = b(["clang", str(gs_o), f"-L{l2_build}", "-lobjc", f"-Wl,-rpath,{l2_build}", "-o", str(gs_exe)]) if c_gs["returncode"] == 0 else {"returncode": -1, "stderr": "compile failed"}
            gs_ldd = b(["ldd", str(gs_exe)])["stdout"] if l_gs["returncode"] == 0 else ""
            gs_run = run_experiment([str(gs_exe)], out_dir=out_dir, timeout=10.0) if l_gs["returncode"] == 0 else None
            gs_kv = parse_kv(gs_run["stdout"]) if gs_run else {}
            l2_results["gnustep_1_7"] = {
                "compile_rc": c_gs["returncode"], "link_rc": l_gs["returncode"],
                "obj_undefined_symbols": nm_list(gs_o, True),
                "ldd_libobjc_lines": [l.strip() for l in gs_ldd.splitlines() if "objc" in l],
                "run": gs_run, "kv": gs_kv,
            }
            (out_dir / "libobjc2_gnustep17.log").write_text(
                (gs_run["stdout"] + "\n[STDERR]\n" + gs_run["stderr"]) if gs_run else (c_gs["stderr"] + "\n" + l_gs["stderr"]), encoding="utf-8")
            if not (gs_run and gs_run["returncode"] == 0 and gs_kv.get("RESULT") == "PASS"):
                failures.append(f"libobjc2 gnustep-1.7 test failed: rc={gs_run['returncode'] if gs_run else None}")

            # (a2) gnustep-2.0 ABI compile + link against bundled libobjc2 1.7
            gs20_o = build / "l2_gnustep20.o"
            gs20_exe = build / "l2_gnustep20"
            c_gs20 = b(["clang", "-O1", "-fobjc-runtime=gnustep-2.0", "-Wno-objc-root-class",
                        f"-I{l2_src}", "-c", str(THIS_DIR / "libobjc2_gnustep20_test.m"), "-o", str(gs20_o)])
            l_gs20 = b(["clang", str(gs20_o), f"-L{l2_build}", "-lobjc", f"-Wl,-rpath,{l2_build}", "-o", str(gs20_exe)]) if c_gs20["returncode"] == 0 else {"returncode": -1, "stderr": "compile failed"}
            gs20_run = run_experiment([str(gs20_exe)], out_dir=out_dir, timeout=10.0) if l_gs20["returncode"] == 0 else None
            gs20_u = nm_list(gs20_o, True) if gs20_o.exists() else []
            l2_results["gnustep_2_0"] = {
                "compile_rc": c_gs20["returncode"],
                "obj_undefined_symbols": gs20_u,
                "link_rc": l_gs20["returncode"],
                "link_stderr": l_gs20["stderr"][-1200:],
                "link_fails_on___objc_load": (l_gs20["returncode"] != 0 and "__objc_load" in l_gs20["stderr"]),
                "run_if_linked": gs20_run,
            }
            (out_dir / "libobjc2_gnustep20.log").write_text(l_gs20["stderr"] + "\n" + l_gs20["stdout"], encoding="utf-8")
            if c_gs20["returncode"] != 0:
                failures.append(f"gnustep-2.0 source failed to compile: {c_gs20['stderr']}")

            # (b) Apple macosx-10.15 ABI on ELF linked to libobjc2
            ap_o = build / "l2_apple_elf.o"
            ap_plain = build / "l2_apple_plain"
            ap_shim_exe = build / "l2_apple_shim"
            shim_o = build / "empty_cache_shim.o"
            c_ap = b(["clang", "-O1", "-target", "x86_64-pc-linux-gnu", "-fobjc-runtime=macosx-10.15",
                      "-Wno-objc-root-class", f"-I{l2_src}", "-c", str(THIS_DIR / "libobjc2_apple_test.m"), "-o", str(ap_o)])
            l_ap_plain = b(["clang", str(ap_o), f"-L{l2_build}", "-lobjc", f"-Wl,-rpath,{l2_build}", "-o", str(ap_plain)]) if c_ap["returncode"] == 0 else {"returncode": -1, "stderr": "compile failed"}
            c_shim = b(["clang", "-c", str(THIS_DIR / "apple_empty_cache_shim.c"), "-o", str(shim_o)])
            l_ap_shim = b(["clang", str(ap_o), str(shim_o), f"-L{l2_build}", "-lobjc", f"-Wl,-rpath,{l2_build}", "-o", str(ap_shim_exe)]) if (l_ap_plain["returncode"] != 0 and c_shim["returncode"] == 0) else {"returncode": -1, "stderr": "skipped plain link succeeded or shim failed"}
            ap_run = run_experiment([str(ap_shim_exe)], out_dir=out_dir, timeout=10.0) if l_ap_shim["returncode"] == 0 else None
            ap_kv = parse_kv(ap_run["stdout"]) if ap_run else {}

            # Also Mach-O compile of the same Apple-ABI test for section/symbol comparison
            ap_macho_o = build / "l2_apple_macho.o"
            from common import SDK as MAC_SDK
            c_ap_macho = b(["clang", "-O1", "-target", "x86_64-apple-macos10.15", "-fobjc-runtime=macosx-10.15",
                            "-isysroot", str(MAC_SDK), "-Wno-objc-root-class", "-Wno-deprecated-declarations",
                            "-c", str(THIS_DIR / "libobjc2_apple_test.m"), "-o", str(ap_macho_o)])

            l2_results["apple_macosx_10_15_abi"] = {
                "elf_compile_rc": c_ap["returncode"],
                "elf_compile_stderr": c_ap["stderr"][-1200:],
                "elf_obj_undefined_symbols": nm_list(ap_o, True) if ap_o.exists() else [],
                "elf_obj_all_symbols_sample": [s for s in nm_list(ap_o) if "OBJC" in s or "classlist" in s],
                "elf_obj_sections": section_names(ap_o) if ap_o.exists() else [],
                "link_without_shim_rc": l_ap_plain["returncode"],
                "link_without_shim_stderr": l_ap_plain["stderr"][-1000:],
                "link_with_empty_cache_symbol_shim_rc": l_ap_shim["returncode"],
                "subprocess_run": ap_run,
                "kv": ap_kv,
                "cls_lookup_nonnull": bool(ap_kv.get("cls_lookup_ptr", "0x0") not in ("0x0", "(nil)", "0", None)),
                "macho_compile_rc": c_ap_macho["returncode"],
                "macho_compile_stderr_tail": c_ap_macho["stderr"][-800:],
                "macho_undefined_symbols": nm_list(ap_macho_o, True) if ap_macho_o.exists() else [],
                "macho_sections": section_names(ap_macho_o) if ap_macho_o.exists() else [],
            }
            (out_dir / "libobjc2_apple_abi.log").write_text(
                ("[link plain stderr]\n" + l_ap_plain["stderr"] + "\n[run stdout/stderr]\n" +
                 (ap_run["stdout"] + "\n" + ap_run["stderr"] if ap_run else "not run")) if c_ap["returncode"] == 0 else c_ap["stderr"],
                encoding="utf-8")

        source_analysis = objc4_dyld_analysis.analyze()

        report = {
            "overall_pass": len(failures) == 0,
            "failures": failures,
            "system_gnu_libobjc": {
                "dispatch_symbols": gnu_msgsend_lines,
                "has_objc_msgSend": has_msgsend_gnu,
                "has_objc_msg_lookup": has_lookup_gnu,
                "headers": gnu_headers,
                "host_run_rc": gnu_run["returncode"] if gnu_run else None,
                "host_run_kv": gnu_kv,
                "host_run_ldd_objc": [l.strip() for l in gnu_ldd.splitlines() if "objc" in l],
            },
            "msg_abi_same_source_comparison": msg_cmp,
            "macho_two_libraries": two_libs_checks,
            "libobjc2_build_and_tests": l2_results,
            "source_analysis": source_analysis,
        }
        write_json(out_dir / "objc-report.json", report)
        print(f"overall_pass={report['overall_pass']}")
        print(f"report_json={out_dir / 'objc-report.json'}")
        print(f"GNU libobjc host run rc={report['system_gnu_libobjc']['host_run_rc']} kv={gnu_kv}")
        if l2_lib_built:
            print(f"libobjc2 gnustep-1.7 run: rc={gs_run['returncode'] if gs_run else None} kv={gs_kv}")
            print(f"libobjc2 gnustep-2.0: compile_rc={c_gs20['returncode']} link_rc={l_gs20['returncode']} fails_on___objc_load={l2_results['gnustep_2_0']['link_fails_on___objc_load']}")
            print(f"libobjc2 Apple ABI: link_plain_rc={l_ap_plain['returncode']} shim_link_rc={l_ap_shim['returncode']} run_rc={ap_run['returncode'] if ap_run else None} signal={ap_run['signal'] if ap_run else None}")
            print(f"Apple ABI stdout: {(ap_run['stdout'] if ap_run else '').strip()!r}")
        if failures:
            for f in failures:
                print(f"FAILURE: {f}", file=sys.stderr)
    return 0 if report["overall_pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
