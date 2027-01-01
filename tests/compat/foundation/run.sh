#!/usr/bin/env bash
# D15/D17 Foundation minimal bridge + CF<->NS acceptance tests.
# Usage:
#   bash tests/compat/foundation/run.sh                      # build private runner (HOST_CC/HOST_CXX, default gcc/g++)
#   HOST_CC=clang HOST_CXX=clang++ bash tests/compat/foundation/run.sh
#   bash tests/compat/foundation/run.sh /abs/path/to/macho-run  # use prebuilt integrated runner
#
# Hard safety rules: never touches repo compat/ or build/compat; runner build (if
# needed) uses a temp copy and -j2. Every guest/preflight/host process runs with
# ulimit -c 0, timeout, </dev/null, an isolated mktemp dir and isolated HOME/TMPDIR.

set -Eeuo pipefail

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)

host_cc=${HOST_CC:-gcc}
host_cxx=${HOST_CXX:-g++}
clang_bin=${CLANG:-clang}

if [[ $# -gt 1 ]]; then
    echo "usage: $0 [runner_path]" >&2
    exit 2
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/d15-foundation-XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT

passed=0
failed=0

pass() {
    passed=$((passed + 1))
    echo "PASS $1"
}
fail() {
    failed=$((failed + 1))
    echo "FAIL $1" >&2
}

# ---------------------------------------------------------------------------
# Runner (private build with Makefile/bindings integration if $1 omitted).
# ---------------------------------------------------------------------------
if [[ $# -eq 0 ]]; then
    mkdir -p "$work/src"
    cp -a "$root/compat" "$work/src/compat"
    # Ensure the delivered source files are used even if repo compat/ changed mid-run.
    cp "$root/compat/foundation_min.cpp" "$root/compat/foundation_min.h" "$work/src/compat/"
    python3 -B "$fx/apply_integration.py" "$work/src/compat" "$fx"

    if make -s -C "$work/src/compat" OUT="$work/runner-out" -j2 CC="$host_cc" CXX="$host_cxx" \
        > "$work/runner-build.log" 2>&1; then
        if grep -E "foundation_min.*(warning:|警告)" "$work/runner-build.log" >/dev/null; then
            fail "runner_build_foundation_warnings_$host_cxx"
            grep -E "foundation_min.*(warning:|警告)" "$work/runner-build.log" >&2
            exit 1
        fi
        runner="$work/runner-out/macho-run"
        echo "BUILT private runner ($host_cc/$host_cxx -j2): $runner"
    else
        fail "runner_build_$host_cxx"
        tail -n 80 "$work/runner-build.log" >&2
        exit 1
    fi
else
    [[ -f $1 && -x $1 ]] || { echo "runner not executable: $1" >&2; exit 2; }
    runner=$(realpath "$1")
    echo "USING given runner: $runner"
fi

# Exports: zero duplicate (library, symbol) rows and all BINDs present.
ulimit -c 0
timeout 10 "$runner" --exports </dev/null > "$work/exports.tsv" 2>"$work/exports.err" || {
    echo "FAIL runner --exports failed" >&2; cat "$work/exports.err" >&2; exit 1;
}
if python3 - "$work/exports.tsv" "$fx/bindings.txt" <<'PY'
import sys
rows = []
for line in open(sys.argv[1]):
    parts = line.rstrip("\n").split("\t")
    if len(parts) >= 2:
        rows.append((parts[0], parts[1]))
assert len(rows) == len(set(rows)), f"duplicate exports found: {len(rows)-len(set(rows))}"
have = set(rows)
binds = []
for line in open(sys.argv[2]):
    s = line.strip()
    if not s.startswith("BIND("):
        continue
    # BIND("lib", "sym", expr) -> first two quoted fields
    q1 = s.index('"'); q2 = s.index('"', q1+1)
    q3 = s.index('"', q2+1); q4 = s.index('"', q3+1)
    binds.append((s[q1+1:q2], s[q3+1:q4]))
missing = [b for b in binds if b not in have]
assert not missing, f"BIND rows missing from runner --exports: {missing}"
print(f"EXPORTS_VERIFIED total={len(rows)} foundation_bind_rows={len(binds)} duplicate_keys=0")
PY
then
    pass "foundation_exports_unique_and_complete"
else
    fail "foundation_exports_unique_and_complete"
fi

# Local tbd set (never writes tests/compat/*.tbd).
mkdir -p "$work/tdb"
cp "$fx/libobjcFoundation.tbd" "$fx/Foundation.tbd" "$work/tdb/"
python3 - "$root/tests/compat/CoreFoundation.tbd" "$work/tdb/CoreFoundationFS.tbd" <<'PY'
import sys
src = open(sys.argv[1]).read()
assert "___CFConstantStringClassReference" in src or "symbols:" in src
if "___CFConstantStringClassReference" not in src:
    src = src.replace("symbols: [ ", "symbols: [ ___CFConstantStringClassReference, ", 1)
open(sys.argv[2], "w").write(src)
PY

libsys_tbd="$root/tests/compat/libSystem.tbd"
foundation_tbd="$work/tdb/Foundation.tbd"
libobjc_tbd="$work/tdb/libobjcFoundation.tbd"
cf_tbd="$work/tdb/CoreFoundationFS.tbd"

guest_flags=(-target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
             -fconstant-cfstrings -fno-objc-arc -fno-objc-exceptions
             -Wall -Wextra -Werror -Wno-objc-root-class -Wno-unused-command-line-argument
             -I"$fx/include" -I"$fx")

# Run a guest/preflight binary in a fresh isolated directory. Sets run_rc, run_dir.
run_in_fresh() { # exe args...
    local exe=$1; shift
    local rdir
    rdir=$(mktemp -d "$work/case-XXXXXXXX")
    run_dir=$rdir
    run_rc=0
    { ( cd "$rdir" && ulimit -c 0 && HOME="$rdir" TMPDIR="$rdir" \
        timeout 10 "$runner" "$exe" "$@" </dev/null >"$rdir/stdout.log" 2>"$rdir/stderr.log" ) \
        || run_rc=$?; } 2>/dev/null
}

expected_guest_passes="string_unicode cross_library_objects collections_ownership number_data_url cf_bridge_identity lifecycle_pools invalid_args_safe"

for opt in 0 1; do
    od="$work/o$opt"
    mkdir -p "$od"
    "$clang_bin" "${guest_flags[@]}" -O"$opt" -dynamiclib \
        -Wl,-install_name,@loader_path/libA.dylib \
        "$fx/lib_a.m" "$foundation_tbd" "$libobjc_tbd" "$cf_tbd" "$libsys_tbd" -o "$od/libA.dylib"
    "$clang_bin" "${guest_flags[@]}" -O"$opt" -dynamiclib \
        -Wl,-install_name,@loader_path/libB.dylib \
        "$fx/lib_b.m" "$od/libA.dylib" "$foundation_tbd" "$libobjc_tbd" "$cf_tbd" "$libsys_tbd" -o "$od/libB.dylib"
    "$clang_bin" "${guest_flags[@]}" -O"$opt" \
        "$fx/main.m" "$od/libA.dylib" "$od/libB.dylib" \
        "$foundation_tbd" "$libobjc_tbd" "$cf_tbd" "$libsys_tbd" -o "$od/main"

    # Static cross-library / two-level Mach-O symbol and bind verification.
    nm_u() { llvm-nm -u "$1"; }
    ok_meta=1
    for sym in '_OBJC_CLASS_$_NSMutableArray' '_OBJC_CLASS_$_NSMutableDictionary' '_OBJC_CLASS_$_NSNumber' \
               '_OBJC_CLASS_$_NSURL' '_OBJC_CLASS_$_NSAutoreleasePool' '___CFConstantStringClassReference' \
               '_guest_foundation_get_cf_object' '_guest_foundation_wrap_cf_object'; do
        nm_u "$od/main" | grep -Fxq "$sym" || { ok_meta=0; echo "missing main undefined $sym" >&2; }
    done
    nm_u "$od/libB.dylib" | grep -Fxq '_OBJC_CLASS_$_TrackingString' || { ok_meta=0; echo "missing cross-lib TrackingString ref in libB" >&2; }
    nm_u "$od/libB.dylib" | grep -Fxq '_OBJC_CLASS_$_NSString' || { ok_meta=0; echo "missing NSString class ref in libB" >&2; }
    llvm-objdump --macho --bind "$od/main" > "$od/main.bind" 2>/dev/null
    grep -q '__cfstring.*___CFConstantStringClassReference' "$od/main.bind" || { ok_meta=0; echo "no __cfstring bind to ___CFConstantStringClassReference" >&2; }
    llvm-objdump --macho --dylibs-used "$od/main" | grep -Fq '/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation' \
        || { ok_meta=0; echo "no LC_LOAD_DYLIB Foundation" >&2; }
    if [[ $ok_meta -eq 1 ]]; then
        pass "foundation_static_metadata_and_symbols_o$opt"
        grep -m 1 '__cfstring.*___CFConstantStringClassReference' "$od/main.bind" | sed 's/^/  BIND_EVIDENCE: /'
    else
        fail "foundation_static_metadata_and_symbols_o$opt"
    fi

    # Positive full guest suite (7 internal test groups, each prints PASS foundation_<name>).
    run_in_fresh "$od/main"
    pos_ok=1
    if [[ $run_rc -ne 0 ]]; then
        pos_ok=0
    fi
    for name in $expected_guest_passes; do
        grep -qx "PASS foundation_${name}" "$run_dir/stdout.log" || pos_ok=0
    done
    grep -q '^FOUNDATION_GUEST_SUMMARY passed=7 failed=0 ' "$run_dir/stdout.log" || pos_ok=0
    if [[ $pos_ok -eq 1 ]]; then
        for name in $expected_guest_passes; do
            pass "foundation_${name}_o${opt}"
        done
        grep '^FOUNDATION_GUEST_SUMMARY' "$run_dir/stdout.log" | sed "s/^/  GUEST_DETAIL o${opt}: /"
        # Assert J runtime alloc/free totals are exactly equal in guest summary.
        sumline=$(grep '^FOUNDATION_GUEST_SUMMARY' "$run_dir/stdout.log" | head -1)
        if [[ $sumline =~ alloc=([0-9]+)\ free=([0-9]+)$ ]] && [[ "${BASH_REMATCH[1]}" == "${BASH_REMATCH[2]}" ]]; then
            pass "foundation_guest_alloc_eq_free_o$opt"
        else
            fail "foundation_guest_alloc_eq_free_o$opt"
        fi
    else
        fail "foundation_guest_suite_o$opt"
        echo "rc=$run_rc" >&2
        cat "$run_dir/stdout.log" "$run_dir/stderr.log" >&2
    fi

    # Negative tests: subprocess must abort with rc=134 (SIGABRT), exact stderr phrase, no AFTER_OOB.
    while IFS='|' read -r mode phrase; do
        run_in_fresh "$od/main" "$mode"
        if [[ $run_rc -eq 134 ]] \
            && grep -Fq "$phrase" "$run_dir/stderr.log" \
            && ! grep -q 'AFTER_OOB' "$run_dir/stdout.log" \
            && ! grep -q 'Segmentation' "$run_dir/stderr.log"; then
            pass "foundation_neg_${mode#neg_}_o${opt}"
            echo "  NEG_DIAG o${opt} ${mode}: $(grep -Fm1 "$phrase" "$run_dir/stderr.log")"
        else
            fail "foundation_neg_${mode#neg_}_o${opt}"
            echo "  rc=$run_rc stderr=$(cat "$run_dir/stderr.log") stdout=$(cat "$run_dir/stdout.log")" >&2
        fi
    done <<'EOF'
neg_array_oob|NSArray objectAtIndex: index 0 out of bounds
neg_char_oob|characterAtIndex: index 5 out of bounds
neg_subrange_oob|substringWithRange: range {2, 2} out of bounds
neg_subrange_wrap|substringWithRange: range {1, 18446744073709551615} out of bounds
neg_fromindex_oob|substringFromIndex: index 4 out of bounds
neg_toindex_oob|substringToIndex: index 4 out of bounds
neg_bad_selector|unrecognized selector 'addObject:'
EOF

    # Preflight: rc=0, JSON ok=true, zero guest output, zero stderr.
    pfdir=$(mktemp -d "$work/preflight-XXXXXXXX")
    pfrc=0
    ( cd "$pfdir" && ulimit -c 0 && HOME="$pfdir" TMPDIR="$pfdir" \
        timeout 10 "$runner" --preflight "$od/main" </dev/null >"$pfdir/p.json" 2>"$pfdir/p.err" ) || pfrc=$?
    if [[ $pfrc -eq 0 && ! -s "$pfdir/p.err" ]] && python3 - "$pfdir/p.json" <<'PY'
import json, sys
text = open(sys.argv[1]).read()
d = json.loads(text)
assert d.get("ok") is True, d.get("ok")
assert "PASS foundation_" not in text and "FOUNDATION_GUEST_SUMMARY" not in text
PY
    then
        pass "foundation_preflight_ok_o${opt}"
        echo "  PREFLIGHT_DETAIL o${opt}: rc=0 ok=true stderr_bytes=0 guest_output_bytes=0"
    else
        fail "foundation_preflight_ok_o${opt}"
        echo "pfrc=$pfrc stderr=$(cat "$pfdir/p.err")" >&2
        head -20 "$pfdir/p.json" >&2 || true
    fi
done

# ---------------------------------------------------------------------------
# Host tests: plain ($host_cxx) and ASan/UBSan/LSan under BOTH clang++ and g++.
# Compiles real CF + minimal real CG support sources (no stubs) into isolated
# object sets. Links objc_rt.cpp BEFORE foundation_min.cpp so objc_rt's static
# unordered_map globals construct before foundation_min's auto-registrar.
# ---------------------------------------------------------------------------
c_sources=(
    cfarray.c cfdata.c cfdate.c cfdictionary.c cfnumber.c cf_object.c cfstring.c
    cfstring_find.c cftimezone.c cf_type.c cfurl.c cfuuid.c
    cgcolor.c coregraphics.c cgpath.c cgaffine.c cggeometry.c cgcontext.c
    cgcontext_path.c cgcontext_clip.c cgbitmap.c
)
cf_incs=$(pkg-config --cflags icu-i18n icu-uc cairo-pdf libpng)
cf_libs=$(pkg-config --libs icu-i18n icu-uc cairo libpng)

compile_c_set() { # out_dir cc extra_flags...
    local outdir=$1 cc=$2
    shift 2
    mkdir -p "$outdir"
    local f base
    for f in "${c_sources[@]}"; do
        base=${f%.c}
        "$cc" -O1 -g -std=c11 -Wall -Wextra $cf_incs "$@" -c "$root/compat/$f" -o "$outdir/$base.o" &
        # Limit parallelism to 4 compile jobs.
        while [[ $(jobs -r | wc -l) -ge 4 ]]; do wait -n || true; done
    done
    wait
}

run_host_bin() { # label bin timeout_sec asan_bool
    local label=$1 bin=$2 tmo=$3 asan=$4
    local hdir hrc=0
    hdir=$(mktemp -d "$work/host-run-XXXXXXXX")
    if [[ $asan -eq 1 ]]; then
        ( cd "$hdir" && ulimit -c 0 && ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 \
            UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
            timeout "$tmo" "$bin" </dev/null >"$hdir/out.log" 2>"$hdir/err.log" ) || hrc=$?
    else
        ( cd "$hdir" && ulimit -c 0 && timeout "$tmo" "$bin" </dev/null >"$hdir/out.log" 2>"$hdir/err.log" ) || hrc=$?
    fi
    if [[ $hrc -eq 0 ]] && grep -q '^FOUNDATION_HOST_PASS ' "$hdir/out.log" \
        && ! grep -Eq 'ERROR: AddressSanitizer|LeakSanitizer|runtime error:' "$hdir/err.log"; then
        pass "$label"
        grep '^FOUNDATION_HOST_' "$hdir/out.log" | sed "s/^/  HOST_DETAIL $label: /"
    else
        fail "$label"
        echo "host rc=$hrc out_bytes=$(wc -c < "$hdir/out.log") err_bytes=$(wc -c < "$hdir/err.log")" >&2
        head -n 20 "$hdir/out.log" >&2
        head -n 40 "$hdir/err.log" >&2
    fi
}

# Plain host set with $host_cxx / $host_cc.
plain_objs="$work/host-objs-plain"
compile_c_set "$plain_objs" "$host_cc"
if "$host_cxx" -std=c++17 -O2 -g -Wall -Wextra -Werror -I"$root/compat" \
    "$fx/host_test.cpp" "$root/compat/objc_rt.cpp" "$root/compat/foundation_min.cpp" \
    "$plain_objs"/*.o $cf_libs -lm -pthread -o "$work/host-plain" >"$work/host-plain-build.log" 2>&1; then
    run_host_bin "foundation_host_plain_${host_cxx}" "$work/host-plain" 15 0
else
    fail "foundation_host_plain_compile_${host_cxx}"
    cat "$work/host-plain-build.log" >&2
fi

# Sanitizer host sets compiled with matching C/C++ sanitizer runtimes (clang & gcc).
asan_cflags=(-fsanitize=address,undefined -fno-omit-frame-pointer)
if command -v clang++ >/dev/null && command -v clang >/dev/null; then
    asan_clang_objs="$work/host-objs-asan-clang"
    compile_c_set "$asan_clang_objs" clang "${asan_cflags[@]}"
    if clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror "${asan_cflags[@]}" -I"$root/compat" \
        "$fx/host_test.cpp" "$root/compat/objc_rt.cpp" "$root/compat/foundation_min.cpp" \
        "$asan_clang_objs"/*.o $cf_libs -lm -pthread -o "$work/host-asan-clang" >"$work/host-asan-clang-build.log" 2>&1; then
        run_host_bin "foundation_host_asan_ubsan_clang" "$work/host-asan-clang" 20 1
    else
        fail "foundation_host_asan_compile_clang"
        tail -n 30 "$work/host-asan-clang-build.log" >&2
    fi
fi

if command -v g++ >/dev/null && command -v gcc >/dev/null; then
    asan_gcc_objs="$work/host-objs-asan-gcc"
    compile_c_set "$asan_gcc_objs" gcc "${asan_cflags[@]}"
    if g++ -std=c++17 -O1 -g -Wall -Wextra -Werror "${asan_cflags[@]}" -I"$root/compat" \
        "$fx/host_test.cpp" "$root/compat/objc_rt.cpp" "$root/compat/foundation_min.cpp" \
        "$asan_gcc_objs"/*.o $cf_libs -lm -pthread -o "$work/host-asan-gcc" >"$work/host-asan-gcc-build.log" 2>&1; then
        run_host_bin "foundation_host_asan_ubsan_gcc" "$work/host-asan-gcc" 20 1
    else
        fail "foundation_host_asan_compile_gcc"
        tail -n 30 "$work/host-asan-gcc-build.log" >&2
    fi
fi

echo "FOUNDATION_RUN_SUMMARY host_cxx=$host_cxx passed=$passed failed=$failed"
if [[ $failed -eq 0 ]]; then
    exit 0
fi
exit 1
