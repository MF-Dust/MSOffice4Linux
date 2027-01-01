#!/usr/bin/env bash
# Host ASan + UBSan + LSan stress test for cf_extra. Usage: run_host_asan.sh [all|gcc|clang]
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
only=${1:-all}
work=$(mktemp -d "${TMPDIR:-/tmp}/cfextra-asan-XXXXXXXX")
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

pkg_cflags=( $(pkg-config --cflags fontconfig freetype2 harfbuzz icu-i18n icu-uc cairo-ft libpng cairo-pdf libxml-2.0) )
pkg_libs=( $(pkg-config --libs fontconfig freetype2 harfbuzz icu-i18n icu-uc cairo-ft libpng cairo-pdf libxml-2.0) -lm -pthread )
inc_flags=(-I"$root/compat" -I"$root/compat/include")

ran=0
for cc in gcc clang; do
    if [[ $only != all && $only != "$cc" ]]; then
        continue
    fi
    case $cc in
        gcc) cxx=g++ ;;
        clang) cxx=clang++ ;;
    esac
    d="$work/$cc"
    mkdir -p "$d"
    objs=()
    for s in "${cf_srcs[@]}" "${cg_srcs[@]}"; do
        o="$d/${s%.c}.o"
        "$cc" -O1 -g -std=c11 -fno-omit-frame-pointer -fsanitize=address,undefined \
            -fno-sanitize-recover=all "${inc_flags[@]}" "${pkg_cflags[@]}" \
            -c "$root/compat/$s" -o "$o"
        objs+=("$o")
    done
    "$cxx" -O1 -g -std=c++17 -Wall -Wextra -Werror -fno-omit-frame-pointer \
        -fsanitize=address,undefined -fno-sanitize-recover=all \
        "${inc_flags[@]}" "${pkg_cflags[@]}" \
        "$root/compat/cf_extra.cpp" "$root/tests/compat/cfextra/host_stress.cpp" \
        "${objs[@]}" "${pkg_libs[@]}" -o "$d/stress"
    echo "== cf_extra host ASan+UBSan+LSan ($cc/$cxx) =="
    (cd "$d" && ulimit -c 0 && ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
        timeout 180 ./stress </dev/null)
    ran=$((ran + 1))
done

if [[ $ran -eq 0 ]]; then
    echo "no compiler selected" >&2
    exit 1
fi
echo "PASS cfextra_host_asan"
