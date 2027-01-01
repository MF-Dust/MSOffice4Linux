#!/usr/bin/env bash
# Build and run the host CoreText prototype stress test with ASan + LSan + UBSan
# under both GCC and Clang (or a subset via $1 = gcc|clang).
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
only=${1:-all}
work=$(mktemp -d "${TMPDIR:-/tmp}/ct-asan-XXXXXXXX")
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
ct_flags=( $(pkg-config --cflags fontconfig freetype2 harfbuzz icu-i18n icu-uc cairo-ft libpng cairo-pdf) )
ld_flags=( $(pkg-config --libs fontconfig freetype2 harfbuzz icu-i18n icu-uc cairo-ft libpng cairo-pdf) -lm -pthread )
inc_flags=(-I"$root/compat" -I"$root/compat/include")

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
            -fno-sanitize-recover=all "${inc_flags[@]}" "${ct_flags[@]}" \
            -c "$root/compat/$s" -o "$o"
        objs+=("$o")
    done
    "$cxx" -O1 -g -std=c++17 -Wall -Wextra -Werror -fno-omit-frame-pointer \
        -fsanitize=address,undefined -fno-sanitize-recover=all \
        "${inc_flags[@]}" "${ct_flags[@]}" \
        "$root/compat/coretext_min.cpp" "$root/tests/compat/coretext/host_stress.cpp" \
        "${objs[@]}" "${ld_flags[@]}" -o "$d/stress"
    echo "== host ASan+UBSan ($cc/$cxx) =="
    (cd "$d" && ulimit -c 0 && ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1 \
        timeout 120 ./stress </dev/null)
    echo "PASS host_asan_${cc}"
done
