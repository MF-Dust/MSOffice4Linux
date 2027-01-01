#!/usr/bin/env bash
# Host unit and multi-thread driver tests for D9.2 TLS.
# Usage:
#   CXX=g++ bash tests/compat/tls/run_host.sh <private-build-OUT-dir>
#   SANITIZE=1 bash tests/compat/tls/run_host.sh <private-build-OUT-dir>
# Requires a private compat source tree with tls.cpp (uses <build_dir>/..? via TLS_SRC override).
set -euo pipefail

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)
sdk=$root/tests/compat

if [[ $# -gt 1 ]]; then
    echo "usage: CXX=<cxx> SANITIZE=0|1 $0 [build-dir]" >&2
    exit 2
fi
build_dir=${1:-$root/build/compat}
if [[ ! -d $build_dir ]]; then
    echo "build dir not found: $build_dir" >&2
    exit 2
fi
build_dir=$(realpath "$build_dir")
tls_src=${TLS_SRC:-$root/compat/tls.cpp}
if [[ ! -f $tls_src ]]; then
    echo "tls.cpp not found at $tls_src (set TLS_SRC to private source copy)" >&2
    exit 2
fi

CXX=${CXX:-g++}
SANITIZE=${SANITIZE:-0}
LLVM_CONFIG=${LLVM_CONFIG:-llvm-config}

mapfile -t OBJS < <(find "$build_dir" -maxdepth 1 -name '*.o' ! -name 'macho_run.o' ! -name 'tls.o' | sort)
mapfile -t ALL_OBJS < <(find "$build_dir" -maxdepth 1 -name '*.o' ! -name 'macho_run.o' | sort)
if [[ ${#ALL_OBJS[@]} -lt 2 ]]; then
    echo "no objects found in $build_dir" >&2
    exit 2
fi

# shellcheck disable=SC2206
LLVM_CXXFLAGS=($("$LLVM_CONFIG" --cxxflags))
# shellcheck disable=SC2206
LLVM_LIBS=($("$LLVM_CONFIG" --ldflags --libs object --system-libs))
# shellcheck disable=SC2206
PKG_CFLAGS=($(pkg-config --cflags cairo-pdf libpng icu-i18n icu-uc))
# shellcheck disable=SC2206
PKG_LIBS=($(pkg-config --libs cairo-pdf libpng icu-i18n icu-uc))

work=$(mktemp -d "${TMPDIR:-/tmp}/tls-host-tests.XXXXXX")
work=$(realpath "$work")
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/home" "$work/tmp" "$work/cwd"

# Build guest fixture executable for host_driver (A and B dylibs + main importing both).
cc_guest=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
          -O2 -I"$root/compat/include" -I"$sdk/include" -L"$sdk")
fxdir=$work/fx
mkdir -p "$fxdir"
"${cc_guest[@]}" -dynamiclib -Wl,-install_name,@rpath/libtls_a.dylib \
    "$fx/fixture_a.c" "$sdk/libSystem.tbd" -o "$fxdir/libtls_a.dylib"
"${cc_guest[@]}" -dynamiclib -Wl,-install_name,@rpath/libtls_b.dylib \
    "$fx/fixture_b.c" "$fxdir/libtls_a.dylib" "$sdk/libSystem.tbd" -o "$fxdir/libtls_b.dylib"
"${cc_guest[@]}" "$fx/fixture_main.c" "$fxdir/libtls_a.dylib" "$fxdir/libtls_b.dylib" \
    "$sdk/libSystem.tbd" -Wl,-rpath,@loader_path -o "$fxdir/guest_main"

SAN_FLAGS=()
if [[ $SANITIZE == 1 ]]; then
    SAN_FLAGS=(-fsanitize=address,undefined -fno-omit-frame-pointer)
    export ASAN_OPTIONS=detect_leaks=1:halt_on_error=1
    export UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
fi

run_host() { # tag cmd...
    local tag=$1
    shift
    local out=$work/$tag.out err=$work/$tag.err rc=0
    ( ulimit -c 0
      cd "$work/cwd"
      HOME="$work/home" TMPDIR="$work/tmp" timeout 15 "$@" </dev/null >"$out" 2>"$err"
    ) || rc=$?
    cat "$out"
    if [[ $rc -ne 0 ]]; then
        cat "$err" >&2
        echo "FAIL host_${tag}: rc=$rc" >&2
        exit 1
    fi
    echo "PASS host_${tag}"
}

# tls.o is compiled with sanitizers too for unit tests (and driver when SANITIZE=1).
"$CXX" "${LLVM_CXXFLAGS[@]}" "${PKG_CFLAGS[@]}" -O1 -g -Wall -Wextra -fexceptions "${SAN_FLAGS[@]}" \
    -I"$root/compat" "$fx/tls_unit_test.cpp" "$tls_src" -pthread -o "$work/tls_unit_test"
run_host unit_test "$work/tls_unit_test"

"$CXX" "${LLVM_CXXFLAGS[@]}" "${PKG_CFLAGS[@]}" -O1 -g -Wall -Wextra -fexceptions "${SAN_FLAGS[@]}" \
    -I"$root/compat" -I"$fx" \
    -c "$tls_src" -o "$work/tls_san.o"

if [[ $SANITIZE == 1 ]]; then
    # Instrument tls.cpp directly; link remaining loader/binding objects from private build.
    LINK_OBJS=("${OBJS[@]}" "$work/tls_san.o")
else
    LINK_OBJS=("${ALL_OBJS[@]}")
fi

"$CXX" "${LLVM_CXXFLAGS[@]}" "${PKG_CFLAGS[@]}" -O1 -g -Wall -Wextra -fexceptions "${SAN_FLAGS[@]}" \
    -I"$root/compat" \
    "$fx/host_driver.cpp" "${LINK_OBJS[@]}" \
    "${LLVM_LIBS[@]}" "${PKG_LIBS[@]}" -lm -pthread -o "$work/host_driver"
run_host multithread_driver "$work/host_driver" "$fxdir/guest_main"
