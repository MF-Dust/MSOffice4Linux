#!/usr/bin/env bash
# Host race & memory sanitizer checks for D11 threading.cpp + BlocksRuntime.
# Runs real clang TSan (ThreadSanitizer) and clang ASan+UBSan+LSan drivers against
# tests/compat/thread/host_test.cpp, with bounded timeouts and isolated HOME/TMPDIR.
# Prints PASS thread_host_tsan and PASS thread_host_asan_ubsan, exits non-zero on failure.
set -uo pipefail

root=$(cd "$(dirname "$0")/../../.." && pwd -P)
cd "$root"

command -v clang >/dev/null || { echo "FAIL clang missing"; exit 1; }
command -v clang++ >/dev/null || { echo "FAIL clang++ missing"; exit 1; }

work=$(mktemp -d)
work=$(realpath "$work")
trap 'rm -rf "$work"' EXIT

rc_all=0

# 1) ThreadSanitizer build (C runtime compiled as C with clang, then linked with clang++ -fblocks).
mkdir -p "$work/tsan"
clang -O1 -g -std=c11 -fPIC -fsanitize=thread -fno-omit-frame-pointer \
    -Wall -Wno-unused-function -Wno-unused-but-set-global \
    -c compat/blocks_runtime/runtime.c -o "$work/tsan/runtime.o" || rc_all=1
clang -O1 -g -std=c11 -fPIC -fsanitize=thread -fno-omit-frame-pointer -Wall \
    -c compat/blocks_runtime/data.c -o "$work/tsan/data.o" || rc_all=1
if ! clang++ -O1 -g -std=c++17 -D_GNU_SOURCE -Wall -Wextra -fblocks \
    -fsanitize=thread -fno-omit-frame-pointer -pthread \
    -Icompat -Icompat/blocks_runtime \
    tests/compat/thread/host_test.cpp compat/threading.cpp \
    "$work/tsan/runtime.o" "$work/tsan/data.o" -o "$work/host_tsan"; then
    rc_all=1
fi

if [[ -x "$work/host_tsan" ]]; then
    t1=$(mktemp -d)
    tsan_rc=0
    (ulimit -c 0; HOME="$t1" TMPDIR="$t1" TSAN_OPTIONS=halt_on_error=1:detect_leaks=1 timeout 60 "$work/host_tsan" </dev/null >"$work/tsan.out" 2>&1) || tsan_rc=$?
    rm -rf "$t1"
    if [[ $tsan_rc == 0 ]] && grep -Fq "HOST_ALL_OK" "$work/tsan.out" && ! grep -Fq "WARNING: ThreadSanitizer" "$work/tsan.out"; then
        echo "PASS thread_host_tsan"
    else
        echo "FAIL thread_host_tsan rc=$tsan_rc"
        sed -n '1,60p' "$work/tsan.out" >&2
        rc_all=1
    fi
else
    rc_all=1
fi

# 2) ASan + UBSan + LeakSanitizer build.
mkdir -p "$work/asan"
clang -O1 -g -std=c11 -fPIC -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Wall -Wno-unused-function -Wno-unused-but-set-global \
    -c compat/blocks_runtime/runtime.c -o "$work/asan/runtime.o" || rc_all=1
clang -O1 -g -std=c11 -fPIC -fsanitize=address,undefined -fno-omit-frame-pointer -Wall \
    -c compat/blocks_runtime/data.c -o "$work/asan/data.o" || rc_all=1
if ! clang++ -O1 -g -std=c++17 -D_GNU_SOURCE -Wall -Wextra -fblocks \
    -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Icompat -Icompat/blocks_runtime \
    tests/compat/thread/host_test.cpp compat/threading.cpp \
    "$work/asan/runtime.o" "$work/asan/data.o" -o "$work/host_asan"; then
    rc_all=1
fi

if [[ -x "$work/host_asan" ]]; then
    t2=$(mktemp -d)
    asan_rc=0
    (ulimit -c 0; HOME="$t2" TMPDIR="$t2" ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 timeout 60 "$work/host_asan" </dev/null >"$work/asan.out" 2>&1) || asan_rc=$?
    rm -rf "$t2"
    if [[ $asan_rc == 0 ]] && grep -Fq "HOST_ALL_OK" "$work/asan.out" && ! grep -Fq "runtime error:" "$work/asan.out"; then
        echo "PASS thread_host_asan_ubsan"
    else
        echo "FAIL thread_host_asan_ubsan rc=$asan_rc"
        sed -n '1,60p' "$work/asan.out" >&2
        rc_all=1
    fi
else
    rc_all=1
fi

exit "$rc_all"
