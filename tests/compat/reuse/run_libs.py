#!/usr/bin/env python3
"""D9.5 low-risk reuse experiments: zlib, SQLite, libxml2."""
from __future__ import annotations

import argparse
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import (  # noqa: E402
    OutputContext, REPO, elf_dynsym_table, load_d5_imports, parse_kv,
    run_build, run_experiment, write_json,
)
import abi_headers_compare  # noqa: E402

THIS_DIR = Path(__file__).resolve().parent


def ldd_resolved(binary: Path, soname_prefix: str) -> str | None:
    r = run_build(["ldd", str(binary)], timeout=20)
    for line in r["stdout"].splitlines():
        if soname_prefix in line and "=>" in line:
            return line.split("=>", 1)[1].strip().split(" ")[0]
    return None


class LoopbackTCPProbe:
    """Ephemeral 127.0.0.1 TCP server counting accepted connections."""

    def __init__(self):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(8)
        self.sock.settimeout(0.2)
        self.port = self.sock.getsockname()[1]
        self.connections = 0
        self.bytes_received = 0
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)

    def __enter__(self):
        self._thread.start()
        return self

    def _run(self):
        while not self._stop.is_set():
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            self.connections += 1
            try:
                conn.settimeout(0.2)
                try:
                    data = conn.recv(1024)
                    self.bytes_received += len(data)
                except (socket.timeout, OSError):
                    pass
            finally:
                try:
                    conn.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                except OSError:
                    pass
                conn.close()

    def __exit__(self, *exc):
        self._stop.set()
        self._thread.join(timeout=2.0)
        self.sock.close()
        return False


def read_prefix(paths: list[Path], max_chars: int = 1800) -> dict:
    for p in paths:
        if p.is_file():
            txt = p.read_text(encoding="utf-8", errors="replace")
            return {"path": str(p), "excerpt": txt[:max_chars]}
    return {"path": None, "excerpt": "NOT FOUND in checked paths"}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None, help="Output directory for build artifacts and JSON report")
    args = ap.parse_args()

    failures: list[str] = []
    with OutputContext(args.out, "d95-libs") as out_dir:
        build = out_dir / "build"
        tmp_zlib = out_dir / "tmp-zlib"
        tmp_sql = out_dir / "tmp-sqlite"
        tmp_xml = out_dir / "tmp-xml"
        build_tmp = out_dir / "build-tmp"
        for d in (build, tmp_zlib, tmp_sql, tmp_xml, build_tmp, tmp_sql / "中文目录"):
            d.mkdir(parents=True, exist_ok=True)

        build_env = {"TMPDIR": str(build_tmp)}
        comp_results = {}

        def compile_probe(src: str, exe: str, extra: list[str]) -> Path:
            out_exe = build / exe
            r = run_build(
                ["clang", "-O2", "-g0", "-Wall", "-Wno-deprecated-declarations", str(THIS_DIR / src),
                 "-o", str(out_exe)] + extra,
                timeout=60,
                env=build_env,
            )
            comp_results[exe] = {"returncode": r["returncode"], "stderr": r["stderr"], "cmd": r["cmd"]}
            if r["returncode"] != 0:
                raise RuntimeError(f"compile {src} failed: {r['stderr']}")
            return out_exe

        zflags = run_build(["pkg-config", "--cflags", "zlib"], timeout=15, env=build_env)["stdout"].split()
        zlibs = run_build(["pkg-config", "--libs", "zlib"], timeout=15, env=build_env)["stdout"].split()
        sflags = run_build(["pkg-config", "--cflags", "sqlite3"], timeout=15, env=build_env)["stdout"].split()
        slibs = run_build(["pkg-config", "--libs", "sqlite3"], timeout=15, env=build_env)["stdout"].split()
        xflags = run_build(["pkg-config", "--cflags", "libxml-2.0"], timeout=15, env=build_env)["stdout"].split()
        xlibs = run_build(["pkg-config", "--libs", "libxml-2.0"], timeout=15, env=build_env)["stdout"].split()

        z_exe = compile_probe("zlib_probe.c", "zlib_probe", zflags + zlibs)
        s_exe = compile_probe("sqlite_probe.c", "sqlite_probe", sflags + slibs)
        x_exe = compile_probe("xml_probe.c", "xml_probe", xflags + xlibs + ["-ldl"])

        z_run = run_experiment([str(z_exe), str(tmp_zlib)], out_dir=out_dir, timeout=15.0)
        s_run = run_experiment([str(s_exe), str(tmp_sql)], out_dir=out_dir, timeout=15.0)
        x_run = run_experiment([str(x_exe), "ns"], out_dir=out_dir, timeout=15.0)

        (out_dir / "zlib_probe.stdout.log").write_text(z_run["stdout"] + "\n[STDERR]\n" + z_run["stderr"], encoding="utf-8")
        (out_dir / "sqlite_probe.stdout.log").write_text(s_run["stdout"] + "\n[STDERR]\n" + s_run["stderr"], encoding="utf-8")
        (out_dir / "xml_probe.stdout.log").write_text(x_run["stdout"] + "\n[STDERR]\n" + x_run["stderr"], encoding="utf-8")

        z_kv = parse_kv(z_run["stdout"])
        s_kv = parse_kv(s_run["stdout"])
        x_kv = parse_kv(x_run["stdout"])

        if z_run["returncode"] != 0 or z_kv.get("RESULT") != "PASS":
            failures.append(f"zlib_probe failed rc={z_run['returncode']} kv={z_kv}")
        if s_run["returncode"] != 0 or s_kv.get("RESULT") != "PASS":
            failures.append(f"sqlite_probe failed rc={s_run['returncode']} kv={s_kv}")
        if x_run["returncode"] != 0 or x_kv.get("RESULT") != "PASS":
            failures.append(f"xml_probe failed rc={x_run['returncode']} kv={x_kv}")

        # XXE loopback TCP server tests + local file:// external-entity tests
        import re as _re
        host_xver = Path("/usr/include/libxml2/libxml/xmlversion.h").read_text(encoding="utf-8", errors="replace")
        http_compiled = bool(_re.search(r"^\s*#\s*define\s+LIBXML_HTTP_ENABLED\b", host_xver, _re.M))
        canary_path = tmp_xml / "canary.txt"
        canary_secret = "CANARY_SECRET_D95_LOCAL_FILE_LEAK_TEST_2026"
        canary_path.write_text(canary_secret, encoding="utf-8")
        canary_url = canary_path.as_uri()

        xxe_cases = {}
        xxe_specs = [
            # (mode, url_or_None, expect_conns_min, expect_conns_zero, expect_loader_called, expect_substituted)
            ("control_noent_no_nonet", None, http_compiled, not http_compiled, False, None),
            ("nonet_noent_off", None, False, True, False, None),           # prompt: no NOENT, NONET -> 0 TCP conns
            ("nonet_noent_on", None, False, True, False, None),            # NONET with NOENT -> 0 TCP conns
            ("deny_loader_noent_on", None, False, True, True, None),       # deny loader + NOENT -> 0 TCP conns, loader called
            ("file_control_noent", canary_url, False, False, False, True), # file:// positive control: NOENT expands canary
            ("file_nonet_noent_off", canary_url, False, False, False, False),
            ("file_nonet_noent_on", canary_url, False, False, False, None), # record whether NONET blocks file://
            ("file_deny_loader_noent_on", canary_url, False, False, True, False), # deny loader blocks file:// canary
        ]
        for mode, url_arg, exp_min_conn, exp_zero_conn, exp_loader, exp_sub in xxe_specs:
            with LoopbackTCPProbe() as server:
                cmd = [str(x_exe), "xxe", str(server.port), mode]
                if url_arg:
                    cmd.append(url_arg)
                r = run_experiment(cmd, out_dir=out_dir, timeout=10.0)
                time.sleep(0.25)  # allow loopback packet delivery before counting
                kv = parse_kv(r["stdout"])
                conns = server.connections
                d_calls = int(kv.get("deny_loader_calls", "0"))
            sub = int(kv.get("entity_substituted", "0"))
            ok = (r["returncode"] == 0 and not r["timed_out"])
            if exp_min_conn:
                ok = ok and conns >= exp_min_conn
            if exp_zero_conn:
                ok = ok and conns == 0
            if exp_loader:
                ok = ok and d_calls >= 1
            if exp_sub is not None:
                ok = ok and (sub == (1 if exp_sub else 0))
            xxe_cases[mode] = {
                "port": server.port,
                "url": url_arg if url_arg else f"http://127.0.0.1:{server.port}/x",
                "returncode": r["returncode"],
                "timed_out": r["timed_out"],
                "tcp_connections_accepted": conns,
                "child_deny_loader_calls": d_calls,
                "entity_substituted": sub,
                "kv": kv,
                "pass": ok,
            }
            if not ok:
                failures.append(f"XXE case {mode} failed: {xxe_cases[mode]}")
            (out_dir / f"xxe_{mode}.log").write_text(r["stdout"] + "\n[STDERR]\n" + r["stderr"], encoding="utf-8")

        # D5 Word symbol coverage vs host ELF dynamic symbols
        libs_host = [
            ("/usr/lib/libz.1.dylib", ldd_resolved(z_exe, "libz.so")),
            ("/usr/lib/libsqlite3.dylib", ldd_resolved(s_exe, "libsqlite3.so")),
            ("/usr/lib/libxml2.2.dylib", ldd_resolved(x_exe, "libxml2.so")),
        ]
        coverage = {}
        for install_name, host_so in libs_host:
            imp = load_d5_imports(install_name)
            table = elf_dynsym_table(Path(host_so)) if host_so else {}
            found_t = [s for s in imp["strong"] if table.get(s[1:]) == "T"]
            found_d = [s for s in imp["strong"] if table.get(s[1:]) == "D"]
            missing = [s for s in imp["strong"] if table.get(s[1:]) not in ("T", "D")]
            coverage[install_name] = {
                "host_so": host_so,
                "strong_count": len(imp["strong"]),
                "weak_count": len(imp["weak"]),
                "weak_symbols": imp["weak"],
                "found_T": len(found_t),
                "found_D": len(found_d),
                "data_symbols": found_d,
                "missing": missing,
                "strong_symbols": imp["strong"],
            }

        # Check libxml2 xmlFree is data slot not function via nm + host behavior
        nm_xml = run_build(["nm", "-D", coverage["/usr/lib/libxml2.2.dylib"]["host_so"]], timeout=20)["stdout"]
        xmlFree_nm_lines = [l for l in nm_xml.splitlines() if l.split()[-1].split("@")[0] == "xmlFree"]

        abi = abi_headers_compare.run_analysis(x_kv, z_kv)
        # zlib LP64 check: size & all 14 field offsets must match
        if not (abi["zlib"]["z_stream_layout"]["size_match"] and not abi["zlib"]["z_stream_layout"]["mismatched_fields"]):
            failures.append("zlib z_stream layout mismatch")
        if not abi["zlib"]["macros"]["all_match"]:
            failures.append(f"zlib status macro mismatch: {abi['zlib']['macros']['mismatches']}")
        if not abi["sqlite3"]["macros"]["all_match"]:
            failures.append(f"sqlite3 macro mismatch: {abi['sqlite3']['macros']['mismatches']}")
        for sname in ["xmlNode", "xmlDoc", "xmlNs", "xmlError"]:
            st = abi["libxml2"]["structs"][sname]
            if not st["fully_size_and_offset_identical"]:
                failures.append(f"{sname} size/offset mismatch: {st}")
        if not abi["libxml2"]["structs"]["xmlAttr"]["offsets_match"]:
            failures.append("xmlAttr common field offsets mismatch")

        licenses = {
            "zlib": read_prefix(sorted(Path("/usr/share/licenses").glob("zlib*/LICENSE.md")) +
                                sorted(Path("/usr/share/licenses").glob("zlib*/*.txt"))),
            "sqlite": read_prefix([Path("/usr/share/licenses/sqlite/license.txt")]),
            "libxml2": read_prefix([Path("/usr/share/licenses/libxml2/Copyright")]),
            "repo_LICENSE": read_prefix([REPO / "LICENSE"], max_chars=2500),
        }

        report = {
            "overall_pass": len(failures) == 0,
            "failures": failures,
            "compiles": comp_results,
            "probes": {
                "zlib": {"returncode": z_run["returncode"], "kv": z_kv},
                "sqlite3": {"returncode": s_run["returncode"], "kv": s_kv},
                "libxml2": {"returncode": x_run["returncode"], "kv": x_kv},
            },
            "xxe_tcp_tests": xxe_cases,
            "xxe_context": {"host_libxml_http_compiled": http_compiled, "canary_url": canary_url},
            "d5_symbol_coverage": coverage,
            "xmlFree_nm": xmlFree_nm_lines,
            "header_abi_comparison": abi,
            "licenses": licenses,
        }
        write_json(out_dir / "libs-report.json", report)
        print(f"overall_pass={report['overall_pass']}")
        print(f"report_json={out_dir / 'libs-report.json'}")
        print(f"zlib rc={z_run['returncode']} z_stream_size={z_kv.get('sizeof_z_stream')} runtime_ver={z_kv.get('zlib_runtime_version')}")
        print(f"sqlite rc={s_run['returncode']} version={s_kv.get('sqlite3_libversion')} threadsafe={s_kv.get('sqlite3_threadsafe_before_init')} trace_prev={s_kv.get("sqlite3_trace_null_prev_ptr")} profile_prev={s_kv.get("sqlite3_profile_null_prev_ptr")}")
        print(f"xml rc={x_run['returncode']} sizeof xmlNode={x_kv.get('sizeof_xmlNode')} xmlDoc={x_kv.get('sizeof_xmlDoc')} xmlAttr={x_kv.get('sizeof_xmlAttr')} xmlNs={x_kv.get('sizeof_xmlNs')} xmlError={x_kv.get('sizeof_xmlError')}")
        print(f"host_libxml_http_compiled={http_compiled}")
        for m, v in xxe_cases.items():
            print(f"xxe {m}: conns={v['tcp_connections_accepted']} deny_calls={v['child_deny_loader_calls']} substituted={v['entity_substituted']} pass={v['pass']}")
        for k, v in coverage.items():
            print(f"coverage {k}: strong={v['strong_count']} T={v['found_T']} D={v['found_D']} missing={len(v['missing'])} host={v['host_so']}")
        if failures:
            for f in failures:
                print(f"FAILURE: {f}", file=sys.stderr)
    return 0 if report["overall_pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
