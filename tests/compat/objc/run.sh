#!/usr/bin/env bash
# D14 Objective-C runtime isolation & acceptance tests.
# Usage:
#   bash tests/compat/objc/run.sh                      # build private runner with HOST_CC/HOST_CXX (default gcc)
#   HOST_CC=clang HOST_CXX=clang++ bash tests/compat/objc/run.sh
#   bash tests/compat/objc/run.sh /abs/path/to/macho-run  # use a prebuilt runner with ObjC hook + bindings
#
# All runs use ulimit -c 0, timeout <= 10s, </dev/null and fresh per-case working dirs.
# Never touches build/compat or repo compat/ source files (uses a temp copy + loader-hook.patch).
set -Eeuo pipefail

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)

host_cc=${HOST_CC:-gcc}
host_cxx=${HOST_CXX:-g++}
clang_bin=${CLANG:-clang}
llvm_nm=${LLVM_NM:-llvm-nm}

work=$(mktemp -d "${TMPDIR:-/tmp}/d14-objc-XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
trap 'rc=$?; echo "FAIL run.sh unexpected error at line $LINENO (rc=$rc)" >&2' ERR

passed=0
failed=0

if [[ $# -gt 1 ]]; then
    echo "usage: $0 [runner_path]" >&2
    exit 2
fi

if [[ $# -eq 1 ]]; then
    if [[ ! -f $1 || ! -x $1 ]]; then
        echo "FAIL runner is not executable: $1" >&2
        exit 2
    fi
    runner=$(realpath "$1")
else
    # Build a private runner from the repo compat/ sources plus the exact delivered patch/bindings.
    cp -a "$root/compat" "$work/compat"
    patch --quiet -d "$work" -p1 --forward < "$fx/loader-hook.patch"
    cp "$root/compat/objc_rt.cpp" "$root/compat/objc_rt.h" "$work/compat/"
    python3 - "$work/compat" "$fx/bindings.txt" <<'PY'
import sys
compat_dir, bind_txt = sys.argv[1], sys.argv[2]

bpath = compat_dir + "/bindings.cpp"
b = open(bpath).read()
if '#include "objc_rt.h"' not in b:
    b = b.replace('#include "bindings.h"\n', '#include "bindings.h"\n#include "objc_rt.h"\n', 1)
anchor = 'const Binding bindings[] = {\n'
assert anchor in b
bind_lines = [ln.strip() for ln in open(bind_txt) if ln.strip().startswith('BIND(')]
b = b.replace(anchor, anchor + ''.join('    ' + ln + '\n' for ln in bind_lines), 1)
open(bpath, 'w').write(b)

mpath = compat_dir + "/Makefile"
m = open(mpath).read()
if '$(OUT)/objc_rt.o' not in m:
    assert '$(OUT)/macho_exports.o ' in m
    m = m.replace('$(OUT)/macho_exports.o ', '$(OUT)/macho_exports.o $(OUT)/objc_rt.o ', 1)
open(mpath, 'w').write(m)
PY
    if ! make -s -C "$work/compat" OUT="$work/runner-out" -j2 CC="$host_cc" CXX="$host_cxx" \
        > "$work/runner-build.log" 2>&1; then
        echo "FAIL private runner build ($host_cxx):" >&2
        cat "$work/runner-build.log" >&2
        exit 1
    fi
    if grep -E "objc_rt.*(warning:|警告)" "$work/runner-build.log" >/dev/null; then
        echo "FAIL warnings in objc_rt compilation:" >&2
        grep -E "objc_rt.*(warning:|警告)" "$work/runner-build.log" >&2
        exit 1
    fi
    runner="$work/runner-out/macho-run"
    echo "BUILT private runner ($host_cc/$host_cxx -j2): $runner"
fi

libsys_tbd="$root/tests/compat/libSystem.tbd"
libobjc_tbd="$fx/libobjc.tbd"

# Build two guest variants:
#  - O0: minimal Clang ObjC optimization (direct alloc + init msgSend paths)
#  - O1: Clang emits objc_alloc / objc_alloc_init optimization calls
guest_common=(-target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
              -fno-objc-arc -fno-objc-exceptions -Wall -Wextra -Werror
              -Wno-objc-root-class -Wno-objc-protocol-method-implementation
              -Wno-unused-command-line-argument -I"$fx")

for opt in 0 1; do
    od="$work/o$opt"
    mkdir -p "$od"
    "${clang_bin}" -target x86_64-apple-macos10.15 -nostdlib -ffreestanding -O"$opt" \
        -Wall -Wextra -Werror -c "$fx/event_log.c" -o "$od/event_log.o"
    "${clang_bin}" "${guest_common[@]}" -O"$opt" -dynamiclib \
        -Wl,-install_name,@loader_path/libA.dylib \
        "$fx/lib_a.m" "$od/event_log.o" "$libobjc_tbd" "$libsys_tbd" -o "$od/libA.dylib"
    "${clang_bin}" "${guest_common[@]}" -O"$opt" -dynamiclib \
        -Wl,-install_name,@loader_path/libB.dylib \
        "$fx/lib_b.m" "$od/libA.dylib" "$libobjc_tbd" "$libsys_tbd" -o "$od/libB.dylib"
    for m in main neg_sel neg_isa neg_req; do
        "${clang_bin}" "${guest_common[@]}" -O"$opt" "$fx/$m.m" \
            "$od/libA.dylib" "$od/libB.dylib" "$libobjc_tbd" "$libsys_tbd" -o "$od/$m"
    done
    # Verify cross-library ObjC class / non-fragile ivar external references exist.
    "$llvm_nm" -u "$od/main" > "$od/main.undefined"
    grep -Fxq '_OBJC_CLASS_$_BaseA' "$od/main.undefined"
    grep -Fxq '_OBJC_CLASS_$_SubB' "$od/main.undefined"
    "$llvm_nm" -u "$od/libB.dylib" > "$od/libB.undefined"
    grep -Fxq '_OBJC_CLASS_$_BaseA' "$od/libB.undefined"
    grep -Fxq '_OBJC_IVAR_$_BaseA.iv_base' "$od/libB.undefined"
    echo "VERIFIED o$opt cross-library undefined symbols (_OBJC_CLASS_\$_BaseA, _OBJC_CLASS_\$_SubB, _OBJC_IVAR_\$_BaseA.iv_base)"
done

# Static offline Mach-O metadata layout verification (24B big method lists, class_ro_t, ivar_t, category_t).
if python3 -B "$fx/check_metadata.py" "$work/o1/libA.dylib" "$work/o1/libB.dylib" > "$work/meta.log" 2>&1 \
    && grep -q '^D14_METADATA_PASS' "$work/meta.log"; then
    cat "$work/meta.log"
    echo "PASS metadata_static_layout"
    passed=$((passed + 1))
else
    cat "$work/meta.log" >&2
    echo "FAIL metadata_static_layout"
    failed=$((failed + 1))
fi

# Guest runs in independent temp dirs, ulimit -c 0, timeout 10s, </dev/null.
guest_rc=0
run_one_guest() { # log_dir exe_name label
    local rdir log exe
    rdir=$(mktemp -d "$work/case-XXXXXXXX")
    log="$rdir/run.log"
    exe="$1"
    guest_rc=0
    { ( cd "$rdir" && ulimit -c 0 && timeout 10 "$runner" "$exe" </dev/null >"$log" 2>&1 ) || guest_rc=$?; } 2>/dev/null
    last_log="$log"
}

for opt in 0 1; do
    run_one_guest "$work/o$opt/main" "main_o$opt"
    if [[ $guest_rc -eq 0 ]] && grep -q '^D14_GUEST_PASS' "$last_log"; then
        grep -E '^(STARTUP|META|D14_GUEST_PASS|GUEST_METRICS)' "$last_log" | sed "s/^/[o$opt] /"
        echo "PASS guest_main_o$opt"
        passed=$((passed + 1))
    else
        echo "FAIL guest_main_o$opt rc=$guest_rc" >&2
        cat "$last_log" >&2
        failed=$((failed + 1))
    fi

    while IFS='|' read -r bin phrase; do
        run_one_guest "$work/o$opt/$bin" "neg_${bin}_o$opt"
        if [[ $guest_rc -ne 0 && $guest_rc -ne 126 && $guest_rc -ne 124 && $guest_rc -ne 137 ]] \
            && grep -Fq "$phrase" "$last_log" \
            && ! grep -q 'SHOULD_NOT_REACH' "$last_log"; then
            echo "PASS neg_${bin}_o$opt"; echo "DIAG neg_${bin}_o$opt: $(grep -F "$phrase" "$last_log" | head -1)"
            passed=$((passed + 1))
        else
            echo "FAIL neg_${bin}_o$opt rc=$guest_rc" >&2
            cat "$last_log" >&2
            failed=$((failed + 1))
        fi
    done <<'EOF'
neg_sel|unrecognized selector 'missingD14Selector:'
neg_isa|unregistered isa
neg_req|required class 'NoSuchRequiredClassForD14'
EOF
done

# Host unit tests (plain + ASan/UBSan/LSan) compiled directly from compat/objc_rt.cpp.
if "$host_cxx" -std=c++17 -O2 -g -Wall -Wextra -Werror -I"$root/compat" \
    "$fx/host_test.cpp" "$root/compat/objc_rt.cpp" -pthread -o "$work/host-plain" 2>"$work/host-compile.log"; then
    hdir=$(mktemp -d "$work/host-XXXXXXXX")
    hrc=0
    ( cd "$hdir" && ulimit -c 0 && timeout 10 "$work/host-plain" </dev/null >"$hdir/run.log" 2>&1 ) || hrc=$?
    if [[ $hrc -eq 0 ]] && grep -q '^D14_HOST_PASS' "$hdir/run.log"; then
        echo "PASS host_unit_plain"; echo "HOST_DETAIL $(grep '^D14_HOST_PASS' "$hdir/run.log")"
        passed=$((passed + 1))
    else
        echo "FAIL host_unit_plain_$host_cxx rc=$hrc" >&2
        cat "$hdir/run.log" >&2
        failed=$((failed + 1))
    fi
else
    echo "FAIL host_unit compile ($host_cxx):" >&2
    cat "$work/host-compile.log" >&2
    failed=$((failed + 1))
fi

if "$host_cxx" -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$root/compat" "$fx/host_test.cpp" "$root/compat/objc_rt.cpp" -pthread -o "$work/host-asan" 2>"$work/host-asan-compile.log"; then
    hdir=$(mktemp -d "$work/hostasan-XXXXXXXX")
    hrc=0
    ( cd "$hdir" && ulimit -c 0 && ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
        timeout 10 "$work/host-asan" </dev/null >"$hdir/run.log" 2>&1 ) || hrc=$?
    if [[ $hrc -eq 0 ]] && grep -q '^D14_HOST_PASS' "$hdir/run.log"; then
        echo "PASS host_unit_asan_ubsan"; echo "HOST_DETAIL $(grep '^D14_HOST_PASS' "$hdir/run.log")"
        passed=$((passed + 1))
    else
        echo "FAIL host_unit_asan_ubsan_$host_cxx rc=$hrc" >&2
        cat "$hdir/run.log" >&2
        failed=$((failed + 1))
    fi
else
    echo "FAIL host_unit ASan compile ($host_cxx):" >&2
    cat "$work/host-asan-compile.log" >&2
    failed=$((failed + 1))
fi

echo "D14_RUN_SUMMARY host_cxx=$host_cxx passed=$passed failed=$failed"
if [[ $failed -eq 0 && $passed -eq 11 ]]; then
    exit 0
fi
exit 1
