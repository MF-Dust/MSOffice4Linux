#!/usr/bin/env python3
"""Shared subprocess and path helpers for D9.5 reuse experiments.

All experiment executables run in isolated child processes with:
  - RLIMIT_CORE = 0 (ulimit -c 0)
  - timeout <= 15 seconds (process group killed on timeout)
  - stdin = /dev/null
  - dedicated HOME and TMPDIR inside the experiment output directory
"""
from __future__ import annotations

import json
import os
import resource
import shutil
import signal
import subprocess
import sys
import tempfile
from pathlib import Path

sys.dont_write_bytecode = True

REPO = Path(__file__).resolve().parents[3]
SDK = REPO / "upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
SDK_LIBCXX = (
    REPO
    / "upstream/darling/Developer/Toolchains/XcodeDefault.xctoolchain/usr/include/c++/v1"
)
LIBOBJC2_UPSTREAM = (
    REPO / "upstream/darling/src/external/cctools-port/cctools/libobjc2"
)
OBJC4_UPSTREAM = REPO / "upstream/darling/src/external/objc4"
DYLD_UPSTREAM = REPO / "upstream/darling/src/external/dyld/src"
D5_WORD_JSON = REPO / "logs/loader-d5-wsvGuvoU/Word.json"

MAX_EXP_TIMEOUT = 15.0


def set_core_limit() -> None:
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def run_experiment(
    argv: list[str],
    *,
    out_dir: Path,
    timeout: float = 10.0,
    env: dict[str, str] | None = None,
    cwd: Path | None = None,
) -> dict:
    """Run an experiment executable in an isolated child process (<=15s)."""
    if timeout > MAX_EXP_TIMEOUT:
        raise ValueError(f"experiment timeout must be <= {MAX_EXP_TIMEOUT}s, got {timeout}")
    out_dir = Path(out_dir)
    env_root = Path(tempfile.mkdtemp(prefix="exp-env-", dir=str(out_dir)))
    home = env_root / "home"
    tmp = env_root / "tmp"
    home.mkdir()
    tmp.mkdir()
    proc_env = {
        "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
        "LANG": "C.UTF-8",
        "LC_ALL": "C.UTF-8",
        "HOME": str(home),
        "TMPDIR": str(tmp),
    }
    if env:
        proc_env.update(env)
    proc = subprocess.Popen(
        [str(a) for a in argv],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        cwd=str(cwd) if cwd else None,
        env=proc_env,
        start_new_session=True,
        preexec_fn=set_core_limit,
    )
    timed_out = False
    try:
        stdout, stderr = proc.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        timed_out = True
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        stdout, stderr = proc.communicate()
    finally:
        shutil.rmtree(env_root, ignore_errors=True)
    rc = proc.returncode
    return {
        "cmd": [str(a) for a in argv],
        "returncode": rc,
        "shell_exit_code": rc if rc >= 0 else 128 - rc,
        "signal": -rc if rc < 0 else None,
        "timed_out": timed_out,
        "stdout": stdout.decode("utf-8", errors="replace"),
        "stderr": stderr.decode("utf-8", errors="replace"),
        "timeout_sec": timeout,
    }


def run_build(
    argv: list[str],
    *,
    timeout: float = 120.0,
    cwd: Path | None = None,
    env: dict[str, str] | None = None,
) -> dict:
    """Run a compiler/build tool (non-guest) with bounded timeout."""
    proc_env = dict(os.environ)
    proc_env["LC_ALL"] = "C.UTF-8"
    proc_env.setdefault("TMPDIR", str(Path.cwd()))
    if env:
        proc_env.update(env)
    p = subprocess.Popen(
        [str(a) for a in argv],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        cwd=str(cwd) if cwd else None,
        env=proc_env,
        start_new_session=True,
        preexec_fn=set_core_limit,
    )
    try:
        out_b, err_b = p.communicate(timeout=timeout)
        rc = p.returncode
        timed_out = False
    except subprocess.TimeoutExpired:
        try:
            os.killpg(p.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        out_b, err_b = p.communicate()
        rc = -1
        timed_out = True
        err_b = err_b + b"\n[BUILD TIMEOUT]\n"
    return {
        "cmd": [str(a) for a in argv],
        "returncode": rc,
        "timed_out": timed_out,
        "stdout": out_b.decode("utf-8", errors="replace") if isinstance(out_b, bytes) else out_b,
        "stderr": err_b.decode("utf-8", errors="replace") if isinstance(err_b, bytes) else err_b,
    }


def parse_kv(text: str) -> dict[str, str]:
    result: dict[str, str] = {}
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        result[key.strip()] = value.strip()
    return result


def write_json(path: Path, data) -> None:
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def load_d5_imports(library: str) -> dict:
    data = json.loads(D5_WORD_JSON.read_text(encoding="utf-8"))
    entries = [
        e for e in data["system_imports"] if e["library"] == library
    ]
    strong = sorted({e["symbol"] for e in entries if not e["weak"]})
    weak = sorted({e["symbol"] for e in entries if e["weak"]})
    return {"strong": strong, "weak": weak}


def elf_dynsym_table(so_path: Path) -> dict[str, str]:
    out = run_build(["nm", "-D", str(so_path)], timeout=30)["stdout"]
    table: dict[str, str] = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 2:
            sym = parts[-1].split("@")[0]
            table[sym] = parts[-2]
    return table


class OutputContext:
    """Context manager for --out: reuses given dir or cleans a temp dir on exit.

    Default temporary build directories live under logs/agent-D/tmp (inside the
    agent's writable, gitignored log area) and are removed on exit.
    """

    def __init__(self, out_arg: str | None, label: str):
        self.out_arg = out_arg
        self.user_supplied = bool(out_arg)
        self.label = label
        self.dir: Path | None = None

    def __enter__(self) -> Path:
        if self.user_supplied:
            self.dir = Path(self.out_arg).resolve()
            self.dir.mkdir(parents=True, exist_ok=True)
        else:
            base = REPO / "logs/agent-D/tmp"
            base.mkdir(parents=True, exist_ok=True)
            self.dir = Path(tempfile.mkdtemp(prefix=f"{self.label}-", dir=str(base)))
        return self.dir

    def __exit__(self, *exc):
        if not self.user_supplied and self.dir is not None:
            shutil.rmtree(self.dir, ignore_errors=True)
        return False
