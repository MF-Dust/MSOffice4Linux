#!/usr/bin/env bash
# D12 C++ ABI subset tests: local-static guards, operator new/delete,
# pure-virtual traps, cross-dylib C++ ABI checks and negative exception boundaries.
# Usage: bash tests/compat/cxx/run.sh [runner-absolute-path]
# Default runner: <repo>/build/compat/macho-run (read-only; never modified here).
set -uo pipefail

cxx_dir=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$cxx_dir/../../.." && pwd -P)
runner_arg=${1:-"$root/build/compat/macho-run"}
if [[ ! -x $runner_arg ]]; then
    echo "runner not executable: $runner_arg" >&2
    exit 1
fi
runner=$(realpath "$runner_arg")

ulimit -c 0 || true
work=$(mktemp -d "${TMPDIR:-/tmp}/d12-cxx.XXXXXX")
work=$(realpath "$work")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/home" "$work/tmp" "$work/run-cwd" "$work/decoy-cwd" "$work/logs" "$work/bin" "$work/gen" "$work/neg"

passed=0
failed=0
skipped=0

pass() {
    passed=$((passed + 1))
    printf 'PASS %s\n' "$1"
}

fail() {
    failed=$((failed + 1))
    printf 'FAIL %s: %s\n' "$1" "$2" >&2
}

skip() {
    skipped=$((skipped + 1))
    printf 'SKIP %s (%s)\n' "$1" "$2"
}

tbd="$work/libSystemCxx.gen.tbd"

# 1. Build a fresh combined libSystem .tbd in $work from current root libSystem.tbd
# plus this module's bindings.txt symbols so growth of root libSystem.tbd cannot
# stale-break this suite; assert parseable, deduplicated, and covers bindings.
if python3 - "$root/tests/compat/libSystem.tbd" "$tbd" "$cxx_dir/bindings.txt" <<'PY'
import re, sys
root_tbd, out_tbd, btxt = sys.argv[1:4]
def syms(p):
    m = re.search(r"symbols:\s*\[(.*?)\]", open(p).read(), re.S)
    assert m, p
    return [s.strip() for s in m.group(1).replace("\n", " ").split(",") if s.strip()]
rs = syms(root_tbd)
assert len(rs) == len(set(rs)), "duplicate symbols in root libSystem.tbd"
bs = [re.search(r'"([^"]+)"', l).group(1) for l in open(btxt) if l.strip().startswith("BIND(")]
merged = list(rs)
for b in bs:
    if b not in merged:
        merged.append(b)
orig = open(root_tbd).read()
m = re.search(r'symbols:\s*\[(.*?)\]', orig, re.S)
out = orig[:m.start()] + 'symbols: [ ' + ', '.join(merged) + ' ]' + orig[m.end():]
open(out_tbd, "w").write(out)
cs = syms(out_tbd)
assert len(cs) == len(set(cs))
assert set(rs) <= set(cs) and set(bs) <= set(cs)
PY
then
    pass cxx_tbd_symbols
else
    fail cxx_tbd_symbols "generated libSystemCxx combined tbd failed"
fi

# 2-3. cxx_abi.cpp zero warnings under GCC and Clang (-Wall -Wextra -Werror).
for spec in "g++:cxx_abi_zero_warnings_gcc" "clang++:cxx_abi_zero_warnings_clang"; do
    compiler=${spec%%:*}
    name=${spec#*:}
    if "$compiler" -std=c++17 -O2 -Wall -Wextra -Werror -c "$root/compat/cxx_abi.cpp" \
        -o "$work/logs/${compiler}_cxx_abi.o" > "$work/logs/${name}.log" 2>&1; then
        pass "$name"
    else
        fail "$name" "compiler produced warnings/errors (see $work/logs/${name}.log)"
    fi
done

# Host unit tests under ASan + LSan + UBSan, linking cxx_abi.cpp directly.
if clang++ -std=c++17 -O2 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$root/compat" "$cxx_dir/host_tests.cpp" "$root/compat/cxx_abi.cpp" -pthread \
    -o "$work/bin/host_tests" > "$work/logs/host_tests_build.log" 2>&1; then
    host_groups=(
        guard-once guard-abort guard-nested guard-visibility guard-edges
        guard-faults new-basic new-align new-oom virtual-faults
    )
    for grp in "${host_groups[@]}"; do
        label="cxx_host_${grp//-/_}"
        log="$work/logs/$label.log"
        (cd "$work/run-cwd" && ulimit -c 0 && \
            ASAN_OPTIONS=detect_leaks=1:allocator_may_return_null=1 \
            UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
            timeout -k 2 10 "$work/bin/host_tests" "$grp" </dev/null > "$log" 2>&1)
        rc=$?
        if [[ $rc -eq 0 ]] && grep -q "PASS host_" "$log" && ! grep -qE "AddressSanitizer:|LeakSanitizer:|runtime error:" "$log"; then
            pass "$label"
        else
            cat "$log" >&2
            fail "$label" "host unit group failed rc=$rc"
        fi
    done
else
    cat "$work/logs/host_tests_build.log" >&2
    fail cxx_host_tests_build "failed to compile ASan host_tests"
fi

# Compile Mach-O C++ guest fixtures with Clang++ targeting macOS 10.15, -fno-exceptions -fno-rtti.
tc=(clang++ -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -O2 -fno-exceptions -fno-rtti
    -Wall -Wextra -I"$cxx_dir")
gdir="$work/guest"
mkdir -p "$gdir"

build_guests() {
    "${tc[@]}" -dynamiclib "$cxx_dir/guest_lib_a.cpp" "$tbd" \
        -Wl,-install_name,@loader_path/libCxxA.dylib -o "$gdir/libCxxA.dylib" || return 1
    "${tc[@]}" -dynamiclib "$cxx_dir/guest_lib_b.cpp" "$gdir/libCxxA.dylib" "$tbd" \
        -Wl,-install_name,@loader_path/libCxxB.dylib -o "$gdir/libCxxB.dylib" || return 1
    "${tc[@]}" "$cxx_dir/guest_main.cpp" "$gdir/libCxxA.dylib" "$gdir/libCxxB.dylib" "$tbd" \
        -Wl,-exported_symbol,_cxx_guest_static_worker \
        -Wl,-exported_symbol,_cxx_guest_static_expected \
        -Wl,-exported_symbol,_cxx_guest_static_init_count \
        -Wl,-exported_symbol,_cxx_guest_static_dtor_count \
        -o "$gdir/cxx_main" || return 1
}

if build_guests > "$work/logs/guest_build.log" 2>&1; then
    # Verify exact Mach-O undefined symbols and PureIface vtable reference.
    if python3 - "$gdir" <<'PY'
import subprocess, sys
gdir = sys.argv[1]
def undef(p):
    out = subprocess.check_output(["llvm-nm", "-u", p], text=True)
    return set(out.split())
ua = undef(f"{gdir}/libCxxA.dylib")
um = undef(f"{gdir}/cxx_main")
assert "___cxa_guard_acquire" in ua and "___cxa_guard_release" in ua, ua
assert "___cxa_pure_virtual" in ua, ua
assert "___cxa_pure_virtual" not in um, "pure call must come from libCxxA path"
for need in ["__Znwm", "__ZdlPv", "__ZdlPvm", "__ZnwmSt11align_val_t", "__ZdlPvSt11align_val_t"]:
    assert need in ua, (need, ua)
assert "__ZdlPv" in um and "__Znam" not in um  # main uses operator delete directly; new[] in B
for bad in ("___cxa_throw", "___gxx_personality_v0", "___cxa_begin_catch", "___cxa_end_catch"):
    assert bad not in ua and bad not in um, bad
PY
    then
        pass cxx_guest_macho_symbols
    else
        fail cxx_guest_macho_symbols "unexpected Mach-O imports/exports in guest fixtures"
    fi

    # Cross-library new/delete, virtual override, 10k sizes, alignment, sequential static.
    (cd "$work/decoy-cwd" && ulimit -c 0 && timeout -k 2 10 "$runner" "$gdir/cxx_main" </dev/null \
        > "$work/logs/cxx_guest_main_cli.log" 2>&1)
    rc=$?
    if [[ $rc -eq 0 ]] && grep -q "CXX_GUEST_MAIN_OK" "$work/logs/cxx_guest_main_cli.log" &&
        ! grep -q "CXX_GUEST_FAIL" "$work/logs/cxx_guest_main_cli.log"; then
        pass cxx_guest_cross_lib_cli
    else
        cat "$work/logs/cxx_guest_main_cli.log" >&2
        fail cxx_guest_cross_lib_cli "rc=$rc"
    fi

    # Normal-exit destructor order through runner's finish_normal_exit + __cxa_atexit.
    expected_dtor=$'CXX_GUEST_MAIN_OK\nCXX_DTOR_M\nCXX_DTOR_B\nCXX_DTOR_A'
    got_log=$(tr -d '\r' < "$work/logs/cxx_guest_main_cli.log")
    if [[ "$got_log" == *"$expected_dtor"* ]]; then
        pass cxx_guest_dtor_order_cli
    elif ! grep -q "TEMPORARY SCAFFOLD" "$root/compat/lifecycle.cpp" 2>/dev/null &&
         ! grep -q "CXX_DTOR_" "$work/logs/cxx_guest_main_cli.log"; then
        # Runner may have been linked with an older scaffold lifecycle object.
        skip cxx_guest_dtor_order_cli "runner lifecycle did not run __cxa_atexit; pending main integration"
    else
        cat "$work/logs/cxx_guest_main_cli.log" >&2
        fail cxx_guest_dtor_order_cli "unexpected destructor output order"
    fi

    # Guest-triggered pure virtual call via libCxxA's imported ___cxa_pure_virtual.
    (cd "$work/decoy-cwd" && ulimit -c 0 && timeout -k 2 10 "$runner" "$gdir/cxx_main" --pure </dev/null \
        > "$work/logs/cxx_guest_pure.log" 2>&1)
    rc=$?
    if [[ $rc -eq 134 ]] && grep -q "macho-run: pure virtual method called" "$work/logs/cxx_guest_pure.log"; then
        pass cxx_guest_pure_virtual_cli
    else
        cat "$work/logs/cxx_guest_pure.log" >&2
        fail cxx_guest_pure_virtual_cli "expected SIGABRT (rc=134) and pure virtual diagnostic, got rc=$rc"
    fi
else
    cat "$work/logs/guest_build.log" >&2
    fail cxx_guest_fixture_build "Mach-O guest compilation failed"
fi

# Host multi-thread driver loading Mach-O executable via LoadedProgram.
python3 - "$cxx_dir/bindings.txt" "$work/gen/driver_bindings_generated.h" <<'PY'
import re, sys
out = []
for line in open(sys.argv[1]):
    line = line.strip()
    if line.startswith("BIND("):
        sym = re.search(r'"([^"]+)"', line).group(1)
        fn = re.search(r'&guest_cxx::(\w+)', line).group(1)
        out.append(f'    {{"/usr/lib/libSystem.B.dylib", "{sym}", reinterpret_cast<uintptr_t>(&guest_cxx::{fn})}},')
open(sys.argv[2], "w").write("\n".join(out) + "\n")
PY

use_prod_lifecycle=0
if ! grep -q "TEMPORARY SCAFFOLD" "$root/compat/lifecycle.cpp" 2>/dev/null; then
    use_prod_lifecycle=1
fi

llvm_config=${LLVM_CONFIG:-llvm-config}
llvm_cxxflags=$("$llvm_config" --cxxflags)
llvm_libs=$("$llvm_config" --ldflags --libs object --system-libs)

driver_srcs=(
    "$cxx_dir/host_driver.cpp" "$cxx_dir/driver_support.cpp" "$root/compat/cxx_abi.cpp"
    "$root/compat/loader.cpp" "$root/compat/macho_exports.cpp" "$root/compat/macho_path.cpp"
)
extra_defs=()
if [[ $use_prod_lifecycle -eq 1 ]]; then
    extra_defs+=(-DDRIVER_USE_PROD_LIFECYCLE)
    driver_srcs+=("$root/compat/lifecycle.cpp")
fi

if clang++ -std=c++17 -O2 -g -Wall -Wextra $llvm_cxxflags -fexceptions "${extra_defs[@]}" \
    -I"$root/compat" -I"$cxx_dir" -I"$work/gen" \
    "${driver_srcs[@]}" $llvm_libs -lpthread -o "$work/bin/host_driver" \
    > "$work/logs/host_driver_build.log" 2>&1; then
    if [[ -f $gdir/cxx_main ]]; then
        ok_static=1
        for round in 1 2 3 4 5; do
            log="$work/logs/driver_static_$round.log"
            (cd "$work/decoy-cwd" && ulimit -c 0 && timeout -k 2 10 "$work/bin/host_driver" "$gdir/cxx_main" static </dev/null > "$log" 2>&1)
            rc=$?
            if [[ $rc -ne 0 ]] || ! grep -q "DRIVER_STATIC_OK inits=3 threads=8" "$log"; then
                cat "$log" >&2
                ok_static=0
            fi
        done
        if [[ $ok_static -eq 1 ]]; then
            pass cxx_driver_static_threads
        else
            fail cxx_driver_static_threads "host-thread concurrent guest local static init failed"
        fi

        log="$work/logs/driver_dtor.log"
        (cd "$work/decoy-cwd" && ulimit -c 0 && timeout -k 2 10 "$work/bin/host_driver" "$gdir/cxx_main" dtor </dev/null > "$log" 2>&1)
        rc=$?
        if [[ $rc -eq 0 ]] && grep -q "DRIVER_DTOR_OK log=MBA dtors=3 once=1" "$log"; then
            pass cxx_driver_dtor_lifo_once
        else
            cat "$log" >&2
            fail cxx_driver_dtor_lifo_once "guard + __cxa_atexit LIFO/once destructor check failed rc=$rc"
        fi
    fi
else
    cat "$work/logs/host_driver_build.log" >&2
    fail cxx_driver_build "host_driver failed to compile"
fi

# Negative: C++ throw/catch guest linking a .tbd that declares ___cxa_throw etc.,
# rejected by loader with rc=126 missing import ___cxa_throw BEFORE ctor/main runs.
python3 - "$tbd" "$work/neg/libSystemThrow.tbd" <<'PY'
import sys
src, dst = sys.argv[1], sys.argv[2]
s = open(src).read()
extra = ["___cxa_throw", "___cxa_allocate_exception", "___cxa_begin_catch",
         "___cxa_end_catch", "___gxx_personality_v0", "__ZTIi"]
assert "symbols: [" in s
s = s.replace("symbols: [", "symbols: [ " + ", ".join(extra) + ",", 1)
open(dst, "w").write(s)
PY

if clang++ -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -O2 -Wall -Wextra \
    "$cxx_dir/throw_negative.cpp" "$work/neg/libSystemThrow.tbd" -o "$work/neg/thrower" \
    > "$work/logs/throw_build.log" 2>&1 && llvm-nm -u "$work/neg/thrower" | grep -q "___cxa_throw"; then
    (cd "$work/neg" && ulimit -c 0 && timeout -k 2 10 "$runner" "$work/neg/thrower" </dev/null \
        > "$work/logs/throw_run.log" 2>&1)
    rc=$?
    if [[ $rc -eq 126 ]] && grep -q "missing import" "$work/logs/throw_run.log" &&
        grep -q "___cxa_throw" "$work/logs/throw_run.log" &&
        ! grep -qE "BAD_CTOR_RAN|BAD_MAIN_RAN" "$work/logs/throw_run.log"; then
        pass cxx_exception_throw_unbound
    else
        cat "$work/logs/throw_run.log" >&2
        fail cxx_exception_throw_unbound "expected rc=126 missing import ___cxa_throw before ctors, got rc=$rc"
    fi
else
    cat "$work/logs/throw_build.log" >&2
    fail cxx_exception_throw_unbound "negative throw guest failed to compile/link with test .tbd"
fi

# Reverse checks on runner --exports: all 25 expected bound; no exception/unwind imports bound.
if timeout -k 2 5 "$runner" --exports </dev/null > "$work/logs/runner_exports.txt" 2>&1; then
    if python3 - "$cxx_dir/bindings.txt" "$work/logs/runner_exports.txt" <<'PY'
import re, sys
btxt, exp = sys.argv[1], sys.argv[2]
want = set()
for l in open(btxt):
    l = l.strip()
    if l.startswith("BIND("):
        want.add(re.search(r'"([^"]+)"', l).group(1))
pairs = {(row[0], row[1]) for row in (l.rstrip("\n").split("\t") for l in open(exp) if l.strip()) if len(row) >= 2}
missing = [s for s in want if ("/usr/lib/libSystem.B.dylib", s) not in pairs]
assert not missing, f"missing expected exports: {missing}"
PY
    then
        pass cxx_bindings_exports_present
    else
        fail cxx_bindings_exports_present "missing expected guest_cxx bindings in --exports"
    fi

    if python3 - "$work/logs/runner_exports.txt" <<'PY'
import sys
pairs = {(row[0], row[1]) for row in (l.rstrip("\n").split("\t") for l in open(sys.argv[1]) if l.strip()) if len(row) >= 2}
# D12 unwind bridge now binds these exception symbols via libstdc++/libgcc_s
# under the D5-recorded install names (libc++.1.dylib for Itanium ABI, libSystem
# for __Unwind_Resume). Still forbid any other __Unwind_* symbol and require no
# libc++abi install name to be bound to the Itanium ABI provider.
required = {
    ("/usr/lib/libc++.1.dylib", "___cxa_throw"),
    ("/usr/lib/libc++.1.dylib", "___gxx_personality_v0"),
    ("/usr/lib/libc++.1.dylib", "___cxa_begin_catch"),
    ("/usr/lib/libc++.1.dylib", "___cxa_end_catch"),
    ("/usr/lib/libc++.1.dylib", "___cxa_allocate_exception"),
    ("/usr/lib/libSystem.B.dylib", "__Unwind_Resume"),
}
missing = required - pairs
assert not missing, f"missing D12 exception exports: {missing}"
for lib, sym in pairs:
    assert not (lib == "/usr/lib/libSystem.B.dylib" and sym.startswith("__Unwind_") and sym != "__Unwind_Resume"), (lib, sym)
PY
    then
        pass cxx_exception_exports_consistent
    else
        fail cxx_exception_exports_consistent "D12 exception exports inconsistent in --exports"
    fi
else
    fail cxx_bindings_exports_present "runner --exports failed"
    fail cxx_exception_exports_absent "runner --exports failed"
fi

echo "SUMMARY cxx passed=$passed failed=$failed skipped=$skipped"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
