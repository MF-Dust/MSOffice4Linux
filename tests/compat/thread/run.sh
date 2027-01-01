#!/usr/bin/env bash
# D11 guest concurrency / Blocks / dispatch test suite.
# Usage: bash tests/compat/thread/run.sh [/absolute/path/to/macho-run]
# Default runner: <repo>/build/compat/macho-run (never rebuilt by this script).
# Host TSan / ASan+UBSan race drivers live in sibling script run-host-race.sh.
set -uo pipefail

root=$(cd "$(dirname "$0")/../../.." && pwd -P)
cd "$root"
runner=${1:-"$root/build/compat/macho-run"}
if [[ "$runner" != /* ]]; then runner="$root/$runner"; fi
if [[ ! -x "$runner" ]]; then
    echo "FAIL runner not executable: $runner" >&2
    exit 1
fi

for tool in clang clang++ llvm-nm timeout; do
    command -v "$tool" >/dev/null || { echo "FAIL missing tool $tool" >&2; exit 1; }
done

work=$(mktemp -d)
work=$(realpath "$work")
trap 'rm -rf "$work"' EXIT

tbd="$root/tests/compat/thread/libSystemThread.tbd"
here="$root/tests/compat/thread"
base_inc="$root/tests/compat/include"
blk_inc="$root/compat/blocks_runtime"

cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
    -fblocks -fno-stack-protector -O1 -Itests/compat/include
    -Itests/compat/thread -Icompat/blocks_runtime)
# Use absolute include paths in case work dir differs (we cd to root above).

# Build one Mach-O guest and record its undefined Mach-O imports for audit.
build_c() {
    local src=$1 out=$2
    local log="$work/$(basename "$out").build.log"
    if ! "${cc[@]}" -I"$here" -I"$blk_inc" "$here/$src" "$tbd" -o "$out" >"$log" 2>&1; then
        echo "FAIL build $src" >&2
        cat "$log" >&2
        exit 1
    fi
    llvm-nm -u "$out" > "$out.u.txt" 2>/dev/null || true
}

build_cxx() {
    local src=$1 out=$2
    local log="$work/$(basename "$out").build.log"
    if ! clang++ -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding \
        -fno-exceptions -fno-rtti -fno-stack-protector -fblocks -O1 \
        -I"$here" -I"$blk_inc" -I"$base_inc" \
        "$here/$src" "$tbd" -o "$out" >"$log" 2>&1; then
        echo "FAIL build $src" >&2
        cat "$log" >&2
        exit 1
    fi
    llvm-nm -u "$out" > "$out.u.txt" 2>/dev/null || true
}

# Execute a guest in its own fresh temp dir with isolated HOME/TMPDIR, ulimit -c 0,
# stdin </dev/null and bounded timeout (<=10s).
run_guest() {
    local bin=$1 out=$2 timeout_s=${3:-10}
    local td
    td=$(mktemp -d "$work/case-XXXXXX")
    local rc=0
    (ulimit -c 0; export HOME="$td" TMPDIR="$td"; timeout "$timeout_s" "$runner" "$bin" </dev/null >"$out.log" 2>&1) || rc=$?
    cp "$out.log" "$out" 2>/dev/null || true
    return "$rc"
}

passed=0
failed=0
skipped=0

expect_case() {
    local name=$1 bin=$2 marker=$3
    local out="$work/$name.out"
    local rc=0
    run_guest "$bin" "$out" 10 || rc=$?
    if [[ $rc == 0 ]] && grep -Fq "$marker" "$out"; then
        echo "PASS thread_$name"
        passed=$((passed + 1))
    else
        echo "FAIL thread_$name rc=$rc (expected 0 and '$marker')"
        sed -n '1,30p' "$out" >&2
        failed=$((failed + 1))
    fi
}

expect_rc126_case() {
    local name=$1 bin=$2 bad_marker=$3 expected_missing_sym=$4
    local out="$work/$name.out"
    local rc=0
    run_guest "$bin" "$out" 10 || rc=$?
    if [[ $rc == 126 ]] && ! grep -Fq "$bad_marker" "$out" && grep -Fq "missing import: /usr/lib/libSystem.B.dylib $expected_missing_sym" "$out"; then
        echo "PASS thread_$name"
        passed=$((passed + 1))
    else
        echo "FAIL thread_$name rc=$rc (expected missing import $expected_missing_sym with rc=126)"
        sed -n '1,30p' "$out" >&2
        failed=$((failed + 1))
    fi
}

# Build all guest binaries (link ONLY libSystemThread.tbd for libSystem).
build_c t_mutex_cond.c "$work/mutex_cond"
build_c t_threads.c "$work/threads"
build_c t_once_tsd.c "$work/once_tsd"
build_c t_cxa_atexit.c "$work/cxa_atexit"
build_c t_blocks.c "$work/blocks"
build_c t_dispatch_serial.c "$work/dispatch_serial"
build_c t_dispatch_conc.c "$work/dispatch_conc"
build_c t_dispatch_main.c "$work/dispatch_main"
build_c missing_pthread_cancel.c "$work/missing_cancel"
build_c missing_dispatch_source.c "$work/missing_ds"
build_c tls_probe.c "$work/tls_probe"
build_c t_tls_isolation.c "$work/tls_isolation"
build_cxx t_cpp_thread_local.cpp "$work/cpp_thread_local"

expect_case mutex_cond "$work/mutex_cond" "MUTEX_COND_OK"
expect_case threads_lifecycle "$work/threads" "THREADS_LIFECYCLE_OK"
expect_case once_tsd "$work/once_tsd" "ONCE_TSD_OK"
expect_case cxa_thread_atexit "$work/cxa_atexit" "CXA_ATEXIT_OK"
expect_case blocks "$work/blocks" "BLOCKS_OK"
expect_case dispatch_serial "$work/dispatch_serial" "DISPATCH_SERIAL_OK"
expect_case dispatch_concurrent_suspend "$work/dispatch_conc" "DISPATCH_CONC_OK"

# Main-queue affinity: verify rc=0 AND exact marker printed from main-queue block.
expect_case dispatch_main_affinity "$work/dispatch_main" "MAIN_QUEUE_MAIN_THREAD_OK"

# Unsupported strong imports stay unbound (rc=126 before main executes).
expect_rc126_case missing_pthread_cancel_unbound "$work/missing_cancel" "UNEXPECTED_CANCEL_BOUND" "_pthread_cancel"
expect_rc126_case missing_dispatch_source_unbound "$work/missing_ds" "UNEXPECTED_DS_BOUND" "_dispatch_source_create"

# D9.2 TLS joint tests: run when runner supports Mach-O TLV descriptors;
# otherwise explicitly SKIP (never count as PASS) for integration re-verification.
tls_rc=0
run_guest "$work/tls_probe" "$work/tls_probe.out" 10 || tls_rc=$?
if [[ $tls_rc == 0 ]] && grep -Fq "TLS_PROBE_OK" "$work/tls_probe.out"; then
    expect_case tls_isolation "$work/tls_isolation" "TLS_ISOLATION_OK"
    expect_case cpp_thread_local_tlv_atexit "$work/cpp_thread_local" "CPP_THREAD_LOCAL_OK"
else
    echo "SKIP thread_tls_isolation (runner D9.2 TLS not integrated; re-run after D9.2 merge)"
    echo "SKIP thread_cpp_thread_local_tlv_atexit (runner D9.2 TLS not integrated; re-run after D9.2 merge)"
    skipped=$((skipped + 2))
fi

echo "SUMMARY thread passed=$passed failed=$failed skipped=$skipped"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
