#!/usr/bin/env bash
# One-click host sanitizer stress test for cf_runloop_min.cpp with real CF sources.
# Runs ASan+UBSan+LSan (PASS cfrunloop_host_asan) and TSan (PASS cfrunloop_host_tsan).
set -uo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
work=$(mktemp -d "${TMPDIR:-/tmp}/cfrunloop-san-XXXXXXXX")
trap 'rm -rf "$work"' EXIT

cf_srcs=(
    cf_object.c cf_type.c cfarray.c cfdictionary.c cfnumber.c cfuuid.c cfdate.c
    cftimezone.c cfdata.c cfstring.c cfstring_find.c cfurl.c
)
cg_srcs=(
    coregraphics.c cgcolor.c cggeometry.c cggeometry_dict.c cgaffine.c cgcontext.c
    cgcontext_path.c cgpath.c cgpath_stroke.c cgbitmap.c cgcontext_clip.c
    cggradient.c cgpng.c
)
blk_srcs=(blocks_runtime/runtime.c blocks_runtime/data.c)

read -r -a pkg_cflags <<< "$(pkg-config --cflags fontconfig freetype2 harfbuzz icu-i18n icu-uc cairo-ft libpng cairo-pdf libxml-2.0)"
read -r -a pkg_libs <<< "$(pkg-config --libs fontconfig freetype2 harfbuzz icu-i18n icu-uc cairo-ft libpng cairo-pdf libxml-2.0)"
inc_flags=(-I"$root/compat" -I"$root/compat/include")

failed=0

# ---- 1. ASan + UBSan + LSan ----
d="$work/asan"
mkdir -p "$d"
objs=()
build_asan=1
for s in "${cf_srcs[@]}" "${cg_srcs[@]}"; do
    o="$d/${s%.c}.o"
    if ! clang -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all \
        -pthread -std=c11 -fPIC "${inc_flags[@]}" "${pkg_cflags[@]}" \
        -c "$root/compat/$s" -o "$o" >"$d/cc.log" 2>&1; then
        build_asan=0
        cat "$d/cc.log" >&2
    fi
    objs+=("$o")
done
for s in "${blk_srcs[@]}"; do
    o="$d/$(basename "${s%.c}").o"
    if ! clang -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all \
        -pthread -std=c11 -fPIC -I"$root/compat/blocks_runtime" \
        -Wno-unused-function -Wno-unused-but-set-global -Wno-unused-parameter \
        -c "$root/compat/$s" -o "$o" >"$d/cc.log" 2>&1; then
        build_asan=0
        cat "$d/cc.log" >&2
    fi
    objs+=("$o")
done

if [[ $build_asan == 1 ]] && clang++ -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined \
    -fno-sanitize-recover=all -pthread -std=c++17 -fblocks -Wall -Wextra -Werror \
    "${inc_flags[@]}" "${pkg_cflags[@]}" \
    "$root/compat/cf_runloop_min.cpp" "$root/tests/compat/cfrunloop/host_asan.cpp" \
    "${objs[@]}" "${pkg_libs[@]}" -lm -o "$d/stress" >"$d/cxx.log" 2>&1; then
    mkdir -p "$d/home"
    rc=0
    (cd "$d" && ulimit -c 0 && HOME="$d/home" TMPDIR="$d/home" \
        ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
        UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
        timeout 30 ./stress </dev/null >"$d/run.log" 2>&1) || rc=$?
    if [[ $rc -eq 0 ]] && grep -Fq "HOST_CFRUNLOOP_SAN_OK" "$d/run.log" \
        && ! grep -Eq "AddressSanitizer|LeakSanitizer|runtime error:|UndefinedBehaviorSanitizer" "$d/run.log"; then
        grep "HOST_STATS" "$d/run.log" || true
        echo "PASS cfrunloop_host_asan"
    else
        echo "FAIL cfrunloop_host_asan rc=$rc" >&2
        sed -n '1,80p' "$d/run.log" >&2
        failed=$((failed + 1))
    fi
else
    echo "FAIL cfrunloop_host_asan compile" >&2
    failed=$((failed + 1))
fi

# ---- 2. ThreadSanitizer ----
t="$work/tsan"
mkdir -p "$t"
tobjs=()
build_tsan=1
for s in "${cf_srcs[@]}" "${cg_srcs[@]}"; do
    o="$t/${s%.c}.o"
    if ! clang -O1 -g -fno-omit-frame-pointer -fsanitize=thread -pthread -std=c11 -fPIC \
        "${inc_flags[@]}" "${pkg_cflags[@]}" \
        -c "$root/compat/$s" -o "$o" >"$t/cc.log" 2>&1; then
        build_tsan=0
        cat "$t/cc.log" >&2
    fi
    tobjs+=("$o")
done
for s in "${blk_srcs[@]}"; do
    o="$t/$(basename "${s%.c}").o"
    if ! clang -O1 -g -fno-omit-frame-pointer -fsanitize=thread -pthread -std=c11 -fPIC \
        -I"$root/compat/blocks_runtime" \
        -Wno-unused-function -Wno-unused-but-set-global -Wno-unused-parameter \
        -c "$root/compat/$s" -o "$o" >"$t/cc.log" 2>&1; then
        build_tsan=0
        cat "$t/cc.log" >&2
    fi
    tobjs+=("$o")
done

if [[ $build_tsan == 1 ]] && clang++ -O1 -g -fno-omit-frame-pointer -fsanitize=thread -pthread \
    -std=c++17 -fblocks -I"$root/compat" -I"$root/compat/include" "${pkg_cflags[@]}" \
    "$root/compat/cf_runloop_min.cpp" "$root/tests/compat/cfrunloop/host_asan.cpp" \
    "${tobjs[@]}" "${pkg_libs[@]}" -lm -o "$t/stress" >"$t/cxx.log" 2>&1; then
    mkdir -p "$t/home"
    trc=0
    (cd "$t" && ulimit -c 0 && HOME="$t/home" TMPDIR="$t/home" \
        TSAN_OPTIONS=halt_on_error=1 timeout 90 ./stress </dev/null >"$t/run.log" 2>&1) || trc=$?
    if [[ $trc -eq 0 ]] && grep -Fq "HOST_CFRUNLOOP_SAN_OK" "$t/run.log" \
        && ! grep -Fq "WARNING: ThreadSanitizer" "$t/run.log"; then
        grep "HOST_STATS" "$t/run.log" || true
        echo "PASS cfrunloop_host_tsan"
    else
        echo "FAIL cfrunloop_host_tsan rc=$trc" >&2
        sed -n '1,80p' "$t/run.log" >&2
        failed=$((failed + 1))
    fi
else
    echo "FAIL cfrunloop_host_tsan compile" >&2
    failed=$((failed + 1))
fi

[[ $failed -eq 0 ]] || exit 1
exit 0
