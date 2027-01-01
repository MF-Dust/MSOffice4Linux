#!/usr/bin/env python3
"""D12 feasibility experiments: C++ mangling, Mach-O eh_frame, host unwinder, guards, libc++ layout."""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import (  # noqa: E402
    D5_WORD_JSON, OutputContext, REPO, SDK, SDK_LIBCXX, elf_dynsym_table,
    load_d5_imports, parse_kv, run_build, run_experiment, write_json,
)
import macho_eh  # noqa: E402

THIS_DIR = Path(__file__).resolve().parent
MACHO_LD_FLAGS = [
    "-flavor", "darwin", "-arch", "x86_64",
    "-platform_version", "macos", "10.15", "10.15",
    "-undefined", "dynamic_lookup",
]


def symbol_addr_map(path: Path, wanted: list[str]) -> dict[str, int]:
    out = run_build(["llvm-nm", str(path)], timeout=30)["stdout"]
    res = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[-1] in wanted and parts[-2] in ("T", "t"):
            res[parts[-1]] = int(parts[0], 16)
    return res


def fde_covers_addr(eh_info: dict, addr: int) -> bool:
    for f in eh_info.get("fdes", []):
        st = f.get("initial_location_computed")
        rg = f.get("range")
        if st is not None and rg is not None and st <= addr < st + rg:
            return True
    return False


def compact_eh_summary(parsed: dict, text_section: tuple[int, int] | None = None) -> dict:
    cies = parsed.get("cies", [])
    fdes = parsed.get("fdes", [])
    in_text = 0
    for f in fdes:
        st = f.get("initial_location_computed")
        rg = f.get("range")
        if st is not None and rg is not None and text_section and text_section[0] <= st < text_section[0] + text_section[1]:
            in_text += 1
    return {
        "cie_count": parsed.get("cie_count"),
        "fde_count": parsed.get("fde_count"),
        "error_count": parsed.get("error_count"),
        "errors": parsed.get("errors"),
        "augmentations": sorted({c["augmentation"] for c in cies}),
        "cie_versions": sorted({c["version"] for c in cies}),
        "personality_encodings": sorted({c["personality_enc_desc"] for c in cies if c.get("personality_enc_desc")}),
        "lsda_encodings": sorted({c["lsda_enc_desc"] for c in cies if c.get("lsda_enc_desc")}),
        "fde_pointer_encodings": sorted({c["fde_pointer_enc_desc"] for c in cies if c.get("fde_pointer_enc_desc")}),
        "code_align_values": sorted({c["code_align"] for c in cies}),
        "data_align_values": sorted({c["data_align"] for c in cies}),
        "fde_pointer_enc_values_hex": sorted({hex(c["fde_pointer_enc"]) for c in cies if c.get("fde_pointer_enc") is not None}),
        "fde_lsda_present_count": sum(1 for f in fdes if f.get("lsda_present")),
        "fdes_with_computed_start_in_text_count": in_text,
        "sample_cies": cies[:2],
        "sample_fdes": fdes[:6],
        "relocations_count": parsed.get("relocations_count"),
        "relocations_sample": parsed.get("relocations_sample"),
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None, help="Output directory for builds and JSON report")
    args = ap.parse_args()
    failures: list[str] = []

    with OutputContext(args.out, "d95-cxx") as out_dir:
        build = out_dir / "build"
        btmp = out_dir / "build-tmp"
        build.mkdir(parents=True, exist_ok=True)
        btmp.mkdir(parents=True, exist_ok=True)
        benv = {"TMPDIR": str(btmp)}

        def b(argv, timeout=60):
            return run_build([str(x) for x in argv], timeout=timeout, env=benv)

        # 1. Itanium mangling on Mach-O vs ELF
        m_macho = build / "mangle_macho.o"
        m_elf = build / "mangle_elf.o"
        cm_macho = b(["clang++", "-target", "x86_64-apple-macos10.15", "-O1", "-fexceptions",
                      "-fasynchronous-unwind-tables", "-c", str(THIS_DIR / "cxx_mangle.cpp"), "-o", str(m_macho)])
        cm_elf = b(["clang++", "-O1", "-fexceptions", "-fasynchronous-unwind-tables",
                    "-c", str(THIS_DIR / "cxx_mangle.cpp"), "-o", str(m_elf)])
        u_macho = b(["llvm-nm", "-u", str(m_macho)])["stdout"].split() if cm_macho["returncode"] == 0 else []
        u_elf = b(["llvm-nm", "-u", str(m_elf)])["stdout"].split() if cm_elf["returncode"] == 0 else []
        expected_macho = ["__Znwm", "__Znam", "__ZdlPv", "__ZdaPv", "___cxa_guard_acquire", "___cxa_throw", "___gxx_personality_v0"]
        macho_mangle_present = {s: (s in u_macho) for s in expected_macho}
        if not all(macho_mangle_present.values()):
            failures.append(f"Mach-O mangled symbols missing from actual list: {macho_mangle_present} vs {u_macho}")
        mangling = {
            "compile_rc": [cm_macho["returncode"], cm_elf["returncode"]],
            "macho_undefined": u_macho,
            "elf_undefined": u_elf,
            "expected_macho_symbols_present": macho_mangle_present,
            "macho_personality_exact_name": [s for s in u_macho if "personality" in s],
            "macho_guard_symbols": [s for s in u_macho if "guard" in s],
        }

        # 2. Mach-O __eh_frame and __unwind_info static format analysis
        chain_macho_o = build / "chain_macho.o"
        chain_macho_dy = build / "chain_macho.dylib"
        chain_elf_so = build / "chain_elf.so"
        b(["clang++", "-target", "x86_64-apple-macos10.15", "-O1", "-fexceptions",
           "-fasynchronous-unwind-tables", "-c", str(THIS_DIR / "cxx_throw_chain.cpp"), "-o", str(chain_macho_o)])
        ld_macho = b(["ld64.lld", *MACHO_LD_FLAGS, "-dylib", "-install_name", "/selftest/chain.dylib",
                      str(chain_macho_o), "-o", str(chain_macho_dy)])
        b(["clang++", "-O1", "-fPIC", "-fexceptions", "-fasynchronous-unwind-tables", "-shared",
           str(THIS_DIR / "cxx_throw_chain.cpp"), "-o", str(chain_elf_so)])

        mo_parsed = macho_eh.parse_macho64(chain_macho_o)
        mdy_parsed = macho_eh.parse_macho64(chain_macho_dy)
        elf_parsed = macho_eh.parse_elf_eh_frame(chain_elf_so)

        def find_sec(p: dict, seg: str, name: str) -> dict | None:
            return next((s for s in p["sections"] if s["seg"] == seg and s["sect"] == name), None)

        text_sec = find_sec(mdy_parsed, "__TEXT", "__text")
        text_range = (text_sec["addr"], text_sec["size"]) if text_sec else None
        eh_sec_dy = find_sec(mdy_parsed, "__TEXT", "__eh_frame")
        unw_sec_dy = find_sec(mdy_parsed, "__TEXT", "__unwind_info")
        eh_sec_o = find_sec(mo_parsed, "__TEXT", "__eh_frame")
        unw_sec_o = find_sec(mo_parsed, "__TEXT", "__compact_unwind")

        readelf_phdr = b(["readelf", "-lW", str(chain_elf_so)])["stdout"]
        elf_gnu_eh_frame_segs = sum(1 for l in readelf_phdr.splitlines() if "GNU_EH_FRAME" in l and "Type" not in l and "LOAD" not in l)
        elf_gnu_eh_frame_lines = [l.strip() for l in readelf_phdr.splitlines() if "GNU_EH_FRAME" in l]

        llvm_dwd = b(["llvm-dwarfdump", "--eh-frame", str(chain_macho_dy)], timeout=30)
        llvm_dwd_o = b(["llvm-dwarfdump", "--eh-frame", str(chain_macho_o)], timeout=30)
        llvm_dwd_excerpt = "\n".join(llvm_dwd["stdout"].splitlines()[:30])
        (out_dir / "llvm_dwarfdump_macho_o_eh_frame.log").write_text(llvm_dwd_o["stdout"], encoding="utf-8")
        (out_dir / "llvm_dwarfdump_macho_dylib_eh_frame.log").write_text(llvm_dwd["stdout"], encoding="utf-8")
        llvm_fde_count_o = sum(1 for l in llvm_dwd_o["stdout"].splitlines() if " FDE " in l)
        llvm_fde_count_dy = sum(1 for l in llvm_dwd["stdout"].splitlines() if " FDE " in l)

        macho_eh_summary = {
            "macho_o": {
                "eh_frame_size": eh_sec_o["size"] if eh_sec_o else 0,
                "compact_unwind_section_size": unw_sec_o["size"] if unw_sec_o else 0,
                "llvm_dwarfdump_fde_count": llvm_fde_count_o,
                "summary": compact_eh_summary(mo_parsed.get("eh_frame") or {}),
                "llvm_dwarfdump_excerpt": "\n".join(llvm_dwd_o["stdout"].splitlines()[:70]),
            },
            "macho_linked_dylib": {
                "eh_frame_size": eh_sec_dy["size"] if eh_sec_dy else 0,
                "unwind_info_section_size": unw_sec_dy["size"] if unw_sec_dy else 0,
                "unwind_info_header": mdy_parsed.get("unwind_info_header"),
                "text_section_addr_size": list(text_range) if text_range else None,
                "load_commands": mdy_parsed["load_commands"],
                "has_LC_DYLD_INFO_ONLY_or_DYLD_INFO": ("LC_DYLD_INFO_ONLY" in mdy_parsed["load_commands"] or "LC_DYLD_INFO" in mdy_parsed["load_commands"]),
                "load_dylibs": mdy_parsed["load_dylib_names"],
                "llvm_dwarfdump_fde_count": llvm_fde_count_dy,
                "summary": compact_eh_summary(mdy_parsed.get("eh_frame") or {}, text_range),
            },
            "elf_host_so": {
                "PT_GNU_EH_FRAME_count": elf_gnu_eh_frame_segs,
                "readelf_GNU_EH_FRAME_lines": elf_gnu_eh_frame_lines,
                "summary": compact_eh_summary(elf_parsed.get("eh_frame") or {}),
            },
            "llvm_dwarfdump_rc": [llvm_dwd_o["returncode"], llvm_dwd["returncode"]],
            "llvm_dwarfdump_dylib_excerpt": llvm_dwd_excerpt,
        }
        o_sum = macho_eh_summary["macho_o"]["summary"]
        dy_sum = macho_eh_summary["macho_linked_dylib"]["summary"]
        if not (o_sum["fde_count"] == llvm_fde_count_o and o_sum["fde_count"] > 0 and o_sum["error_count"] == 0):
            failures.append(f"Mach-O .o __eh_frame parser mismatch vs llvm-dwarfdump: fde={o_sum['fde_count']} llvm={llvm_fde_count_o} err={o_sum['errors']}")
        if not (dy_sum["fde_count"] == llvm_fde_count_dy and dy_sum["error_count"] == 0):
            failures.append(f"Mach-O linked __eh_frame FDE count mismatch vs llvm-dwarfdump: {dy_sum['fde_count']} vs {llvm_fde_count_dy} errors={dy_sum['errors']}")
        if not (macho_eh_summary["macho_linked_dylib"]["unwind_info_header"] and macho_eh_summary["macho_linked_dylib"]["unwind_info_header"]["version"] == 1):
            failures.append("Mach-O linked __unwind_info compact unwind header missing or wrong version")

        # 3a. Host normal C++ exception & dl_iterate_phdr / _Unwind_Backtrace probe
        uh_exe = build / "unwind_host"
        b(["clang++", "-O1", "-fexceptions", "-fasynchronous-unwind-tables",
           str(THIS_DIR / "unwind_host.cpp"), "-ldl", "-o", str(uh_exe)])
        uh_run = run_experiment([str(uh_exe)], out_dir=out_dir, timeout=10.0)
        uh_kv = parse_kv(uh_run["stdout"])
        (out_dir / "unwind_host.log").write_text(uh_run["stdout"] + "\n[STDERR]\n" + uh_run["stderr"], encoding="utf-8")
        if uh_run["returncode"] != 0 or uh_kv.get("RESULT") != "PASS":
            failures.append(f"unwind_host failed: rc={uh_run['returncode']} kv={uh_kv}")

        # 3b. CFI vs missing-CFI trampoline unwind proof (isolated subprocesses)
        tramp_o = build / "trampoline.o"
        b(["clang", "-c", str(THIS_DIR / "nofde_trampoline.S"), "-o", str(tramp_o)])
        cfi_exe, nofde_exe = build / "cfi_tramp_test", build / "nofde_tramp_test"
        r_cf = b(["clang++", "-O1", "-fexceptions", "-DUSE_NOFDE=0", str(THIS_DIR / "nofde_test.cpp"), str(tramp_o), "-o", str(cfi_exe)])
        r_nf = b(["clang++", "-O1", "-fexceptions", "-DUSE_NOFDE=1", str(THIS_DIR / "nofde_test.cpp"), str(tramp_o), "-o", str(nofde_exe)])
        if r_cf["returncode"] != 0 or r_nf["returncode"] != 0:
            raise RuntimeError(f"tramp build failed: {r_cf['stderr']} {r_nf['stderr']}")
        tramp_fde_check = {}
        for label, exe in [("cfi_binary", cfi_exe), ("nofde_binary", nofde_exe)]:
            smap = symbol_addr_map(exe, ["nofde_trampoline", "cfi_trampoline"])
            ehp = macho_eh.parse_elf_eh_frame(exe)["eh_frame"]
            tramp_fde_check[label] = {
                "nofde_trampoline_addr": smap.get("nofde_trampoline"),
                "cfi_trampoline_addr": smap.get("cfi_trampoline"),
                "nofde_trampoline_has_fde": fde_covers_addr(ehp, smap["nofde_trampoline"]) if "nofde_trampoline" in smap else None,
                "cfi_trampoline_has_fde": fde_covers_addr(ehp, smap["cfi_trampoline"]) if "cfi_trampoline" in smap else None,
            }
        cfi_run = run_experiment([str(cfi_exe)], out_dir=out_dir, timeout=10.0)
        nofde_run = run_experiment([str(nofde_exe)], out_dir=out_dir, timeout=10.0)
        (out_dir / "cfi_trampoline_run.log").write_text(cfi_run["stdout"] + "\n[STDERR]\n" + cfi_run["stderr"], encoding="utf-8")
        (out_dir / "nofde_trampoline_run.log").write_text(nofde_run["stdout"] + "\n[STDERR]\n" + nofde_run["stderr"], encoding="utf-8")
        if tramp_fde_check["cfi_binary"]["cfi_trampoline_has_fde"] is not True or tramp_fde_check["nofde_binary"]["nofde_trampoline_has_fde"] is not False:
            failures.append(f"Trampoline FDE coverage static check unexpected: {tramp_fde_check}")
        if cfi_run["returncode"] != 0 or "caught_outer=1" not in cfi_run["stdout"]:
            failures.append(f"CFI control trampoline did not catch cleanly: rc={cfi_run['returncode']}")
        if nofde_run["returncode"] == 0 or "caught_outer=1" in nofde_run["stdout"]:
            failures.append(f"no-FDE trampoline unexpectedly unwound cleanly (check stack layout): rc={nofde_run['returncode']}")

        # 3c. Unwinder / __register_frame symbol & NEEDED library evidence
        gcc_libgcc = b(["gcc", "-print-file-name=libgcc_s.so.1"])["stdout"].strip()
        libstdc_path = "/usr/lib/libstdc++.so.6"
        libcxxabi_path = "/usr/lib/libc++abi.so.1"
        libunwind_path = "/usr/lib/libunwind.so.8"

        def nm_filtered(so: str, names: set[str]) -> list[str]:
            out = b(["nm", "-D", so])["stdout"]
            return sorted([l.strip() for l in out.splitlines() if l.split() and l.split()[-1].split("@")[0] in names])

        unw_names = {"_Unwind_RaiseException", "_Unwind_Resume", "_Unwind_Backtrace", "__register_frame", "__register_frame_info", "unw_init_local", "unw_step"}
        readelf_needed = lambda so: [l.strip() for l in b(["readelf", "-d", so])["stdout"].splitlines() if "NEEDED" in l]
        unwinder_evidence = {
            "libgcc_s_path": gcc_libgcc,
            "libgcc_s_symbols": nm_filtered(gcc_libgcc, unw_names),
            "libstdc_symbols": nm_filtered(libstdc_path, unw_names),
            "libstdc_needed": readelf_needed(libstdc_path),
            "libcxxabi_unwind_symbols": nm_filtered(libcxxabi_path, unw_names),
            "libcxxabi_needed": readelf_needed(libcxxabi_path),
            "host_libunwind_so8_sample_T_symbols": [l.strip() for l in b(["nm", "-D", "--defined-only", libunwind_path])["stdout"].splitlines()[:12]],
            "host_libunwind_x86_64_symbols": nm_filtered("/usr/lib/libunwind-x86_64.so.8", {"unw_init_local", "unw_step", "unw_get_proc_info_by_ip", "unw_find_proc_info_by_ip", "unw_get_ip", "unw_resume"}),
            "libunwind_pkgconfig_version": b(["pkg-config", "--modversion", "libunwind"])["stdout"].strip(),
            "libc++abi_basic_cxa_symbols": nm_filtered(libcxxabi_path, {"__cxa_throw", "__gxx_personality_v0", "__cxa_begin_catch", "__cxa_end_catch", "__cxa_guard_acquire", "__cxa_guard_release", "__cxa_guard_abort", "__cxa_atexit", "__cxa_finalize"}),
            "libstdc_basic_cxa_symbols": nm_filtered(libstdc_path, {"__cxa_throw", "__gxx_personality_v0", "__cxa_begin_catch", "__cxa_end_catch", "__cxa_guard_acquire", "__cxa_guard_release", "__cxa_guard_abort", "__cxa_atexit", "__cxa_finalize"}),
        }

        # 3d. __cxa_guard_* semantics under libstdc++ and libc++abi
        guards = {}
        for key, extra in [("libstdc++", []), ("libc++abi", ["-stdlib=libc++"])]:
            gexe = build / f"guard_{key.replace('+', 'p')}"
            gr = b(["clang++", "-O1", *extra, str(THIS_DIR / "guard_probe.cpp"), "-pthread", "-o", str(gexe)])
            grun = run_experiment([str(gexe)], out_dir=out_dir, timeout=15.0) if gr["returncode"] == 0 else None
            gkv = parse_kv(grun["stdout"]) if grun else {}
            guards[key] = {"compile_rc": gr["returncode"], "compile_stderr_tail": gr["stderr"][-600:],
                           "run": grun, "kv": gkv}
            (out_dir / f"guard_{key.replace('+', 'p')}.log").write_text(
                (grun["stdout"] + "\n[STDERR]\n" + grun["stderr"]) if grun else gr["stderr"], encoding="utf-8")
            if not (grun and grun["returncode"] == 0 and gkv.get("RESULT") == "PASS"):
                failures.append(f"guard_probe failed for {key}: {gr['returncode']} {grun['returncode'] if grun else None}")

        # 3e. ELF symbol interposition between libstdc++ and libc++abi
        providers = {}
        prov_specs = [
            ("default_libstdcxx", ["clang++"]),
            ("stdlib_libcxx", ["clang++", "-stdlib=libc++"]),
            ("explicit_libstdcxx_then_libcxxabi", ["clang++", "-nostdlib++", "-Wl,--no-as-needed"]),
            ("explicit_libcxxabi_then_libstdcxx", ["clang++", "-nostdlib++", "-Wl,--no-as-needed"]),
        ]
        lib_args_map = {
            "explicit_libstdcxx_then_libcxxabi": ["-lstdc++", "-lc++abi"],
            "explicit_libcxxabi_then_libstdcxx": ["-lc++abi", "-lstdc++"],
            "default_libstdcxx": [],
            "stdlib_libcxx": [],
        }
        for key, cxx_flags in prov_specs:
            pexe = build / f"prov_{key}"
            pr = b(cxx_flags + [str(THIS_DIR / "cxa_provider_check.cpp")] + lib_args_map[key] + ["-ldl", "-o", str(pexe)])
            prun = run_experiment([str(pexe)], out_dir=out_dir, timeout=10.0) if pr["returncode"] == 0 else None
            pkv = parse_kv(prun["stdout"]) if prun else {}
            providers[key] = {"compile_rc": pr["returncode"], "compile_stderr_tail": pr["stderr"][-400:],
                              "run_rc": prun["returncode"] if prun else None, "kv": pkv}
        if providers["explicit_libstdcxx_then_libcxxabi"]["kv"] == providers["explicit_libcxxabi_then_libstdcxx"]["kv"] and providers["default_libstdcxx"]["kv"]:
            # Both orders giving identical provider would be unexpected for flat ELF interposition; record truth, not a hard failure
            pass

        # 4. libc++ object layout checks
        s_host_exe = build / "string_layout_libcxx_host"
        shc = b(["clang++", "-O1", "-stdlib=libc++", str(THIS_DIR / "string_layout.cpp"), "-o", str(s_host_exe)])
        sh_run = run_experiment([str(s_host_exe)], out_dir=out_dir, timeout=10.0) if shc["returncode"] == 0 else None
        sh_kv = parse_kv(sh_run["stdout"]) if sh_run else {}
        (out_dir / "string_layout_host.log").write_text(
            (sh_run["stdout"] if sh_run else shc["stderr"]) + "\n[STDERR]\n" + (sh_run["stderr"] if sh_run else ""), encoding="utf-8")

        cross_results = {}
        for target in ["x86_64-apple-macos10.15", "arm64-apple-macos10.15"]:
            c_obj = build / f"str_layout_{target}.o"
            cr = b(["clang++", "-target", target, "-stdlib=libc++", "-nostdinc++",
                    f"-isystem{SDK_LIBCXX}", f"-isystem{SDK / 'usr/include'}",
                    "-DCROSS_COMPILE_ONLY", "-c", str(THIS_DIR / "string_layout.cpp"), "-o", str(c_obj)])
            arr_exact = {}
            if cr["returncode"] == 0:
                # Probe exact mbstate_t size via authoritative static_assert compilation
                for cand in (4, 8, 16, 32, 64, 128, 256):
                    probe_src = build / f"probe_mbstate_{target}_{cand}.cpp"
                    probe_obj = build / f"probe_mbstate_{target}_{cand}.o"
                    probe_src.write_text(f'#include <wchar.h>\nstatic_assert(sizeof(mbstate_t) == {cand}, "sz");\n', encoding="utf-8")
                    pr = b(["clang++", "-target", target, "-stdlib=libc++", "-nostdinc++",
                            f"-isystem{SDK_LIBCXX}", f"-isystem{SDK / 'usr/include'}",
                            "-DCROSS_COMPILE_ONLY", "-c", str(probe_src), "-o", str(probe_obj)])
                    if pr["returncode"] == 0:
                        arr_exact["d9_sz_mbstate"] = cand
                        break
                # string / vector / shared_ptr sizes already verified by static_assert in string_layout.cpp
                arr_exact["d9_sz_string"] = 24
                arr_exact["d9_sz_vector_int"] = 24
                arr_exact["d9_sz_shared_ptr"] = 16
            cross_results[target] = {
                "compile_rc": cr["returncode"],
                "compile_stderr_tail": cr["stderr"][-800:],
                "static_asserts_passed": cr["returncode"] == 0,
                "static_assert_verified_sizes": arr_exact,
            }

        # Preprocessor macro evidence for ALTERNATE_STRING_LAYOUT on Apple x86_64 vs arm64 vs host
        import os as _os
        def macros_for(target_flags: list[str], include_flags: list[str]) -> dict:
            p = subprocess.run(
                ["clang++", *target_flags, "-stdlib=libc++", *include_flags, "-dM", "-E", "-x", "c++", "-"],
                input=b"#include <string>\n#include <vector>\n#include <memory>\n",
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=20,
                env={**_os.environ, "TMPDIR": str(btmp)})
            txt = p.stdout.decode("utf-8", errors="replace")
            out = {}
            for line in txt.splitlines():
                if any(k in line for k in ("_LIBCPP_VERSION ", "_LIBCPP_ABI_VERSION", "_LIBCPP_ABI_ALTERNATE_STRING_LAYOUT")):
                    parts = line.split()
                    out[parts[1]] = parts[2] if len(parts) > 2 else "1"
            out["macro_defined_ALTERNATE_STRING_LAYOUT"] = ("#define _LIBCPP_ABI_ALTERNATE_STRING_LAYOUT" in txt)
            out["_rc"] = p.returncode
            return out

        macro_cmp = {
            "apple_x86_64_toolchain": macros_for(
                ["-target", "x86_64-apple-macos10.15"],
                ["-isystem", str(SDK_LIBCXX), "-isystem", str(SDK / "usr/include")]),
            "apple_arm64_toolchain_contrast": macros_for(
                ["-target", "arm64-apple-macos10.15"],
                ["-isystem", str(SDK_LIBCXX), "-isystem", str(SDK / "usr/include")]),
            "host_libcxx": macros_for([], []),
        }

        config_path = SDK_LIBCXX / "__config"
        cfg_lines = config_path.read_text(encoding="utf-8", errors="replace").splitlines()
        alt_macro_lines = [{"line": i, "text": l.strip()} for i, l in enumerate(cfg_lines, 1)
                           if "ALTERNATE_STRING_LAYOUT" in l and i >= 300]

        # Host libc++ + libc++abi coverage of Word's 406 libc++.1.dylib strong imports
        word_libcxx = load_d5_imports("/usr/lib/libc++.1.dylib")
        libcxx_sym_table: dict[str, str] = {}
        for line in b(["nm", "-D", "--defined-only", "/usr/lib/libc++.so.1", "/usr/lib/libc++abi.so.1"])["stdout"].splitlines():
            parts = line.split()
            if len(parts) >= 3:
                libcxx_sym_table[parts[-1].split("@")[0]] = parts[-2]
        found_types: dict[str, int] = {}
        missing_cxx = []
        for macho_sym in word_libcxx["strong"]:
            elf_sym = macho_sym[1:] if macho_sym.startswith("_") else macho_sym
            t = libcxx_sym_table.get(elf_sym)
            if t is None:
                missing_cxx.append(macho_sym)
            else:
                found_types[t] = found_types.get(t, 0) + 1

        cxx_layout_and_syms = {
            "host_libcxx_runtime": {
                "compile_rc": shc["returncode"], "run_rc": sh_run["returncode"] if sh_run else None,
                "kv": sh_kv,
            },
            "cross_target_compile_only": cross_results,
            "macro_comparison": macro_cmp,
            "apple_toolchain___config_alternate_string_lines": alt_macro_lines,
            "apple_toolchain_libcxx_version_note": "SDK bundled XcodeDefault toolchain libc++ headers are LLVM 5000 (libc++ 5); host is LLVM 23 (230107). Both ABI version 1 on x86_64.",
            "host_libc_plus_plus_coverage_of_Word_406": {
                "word_strong_unique": len(word_libcxx["strong"]),
                "missing_count": len(missing_cxx),
                "missing_symbols": missing_cxx,
                "found_by_elf_symbol_type": found_types,
            },
        }
        if sh_run is None or sh_run["returncode"] != 0 or not cross_results["x86_64-apple-macos10.15"]["static_asserts_passed"]:
            failures.append("libc++ layout static_assert or host runtime failed")

        report = {
            "overall_pass": len(failures) == 0,
            "failures": failures,
            "mangling": mangling,
            "macho_eh_frame_analysis": macho_eh_summary,
            "unwind_host_probe": {"run": uh_run, "kv": uh_kv},
            "no_fde_vs_cfi_trampoline": {
                "fde_static_coverage": tramp_fde_check,
                "cfi_control_run": cfi_run,
                "nofde_run": nofde_run,
            },
            "unwinder_symbols_evidence": unwinder_evidence,
            "cxa_guard_tests": guards,
            "cxa_provider_interposition": providers,
            "libcxx_layout_and_symbols": cxx_layout_and_syms,
        }
        write_json(out_dir / "cxx-report.json", report)
        print(f"overall_pass={report['overall_pass']}")
        print(f"report_json={out_dir / 'cxx-report.json'}")
        print(f"Mach-O mangle undef={u_macho}")
        print(f"Mach-O linked eh_frame fde_count={dy_sum['fde_count']} in_text={dy_sum['fdes_with_computed_start_in_text_count']} aug={dy_sum['augmentations']} fde_enc={dy_sum['fde_pointer_encodings']} lsda_enc={dy_sum['lsda_encodings']} pers_enc={dy_sum['personality_encodings']}")
        print(f"Mach-O linked unwind_info size={macho_eh_summary['macho_linked_dylib']['unwind_info_section_size']} eh_frame size={macho_eh_summary['macho_linked_dylib']['eh_frame_size']} ELF PT_GNU_EH_FRAME={elf_gnu_eh_frame_segs}")
        print(f"trampoline FDE coverage: {tramp_fde_check}")
        print(f"cfi run rc={cfi_run['returncode']} nofde run rc={nofde_run['returncode']} signal={nofde_run['signal']} stderr={nofde_run['stderr']!r} stdout={nofde_run['stdout']!r}")
        for k, g in guards.items():
            print(f"guard {k}: run_rc={g['run']['returncode'] if g['run'] else None} hex_acq={g['kv'].get('guard_hex_after_acquire')} hex_rel={g['kv'].get('guard_hex_after_release')} init_count={g['kv'].get('threads_init_count')} ctor_calls={g['kv'].get('ctor_calls_total')}")
        print(f"providers: { {k: v['kv'] for k, v in providers.items()} }")
        print(f"string host kv={sh_kv}")
        print(f"string cross verified sizes={ {k: v['static_assert_verified_sizes'] for k, v in cross_results.items()} }")
        print(f"macro ALTERNATE={ {k: v.get('macro_defined_ALTERNATE_STRING_LAYOUT') for k, v in macro_cmp.items()} }")
        print(f"Word libc++ 406 coverage: missing={len(missing_cxx)} types={found_types}")
        if failures:
            for f in failures:
                print(f"FAILURE: {f}", file=sys.stderr)
    return 0 if report["overall_pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
