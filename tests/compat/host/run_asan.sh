#!/usr/bin/env bash
# Compile loader + preflight + runtime modules with ASan/UBSan and verify
# non-executing preflight (no PROT_EXEC pages, no constructor side effects) and
# clean execution in fresh host processes. Usage: run_asan.sh [OUT_PARENT]
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
out_parent=${1:-$(mktemp -d "${TMPDIR:-/tmp}/compat-asan-XXXXXXXX")}
mkdir -p "$out_parent"
ulimit -c 0

obj="$out_parent/asan-obj"
rm -rf "$obj"
mkdir -p "$obj/blocks_runtime"
LLVM_CXXFLAGS=$(llvm-config --cxxflags)
CT_CFLAGS=$(pkg-config --cflags fontconfig freetype2 harfbuzz icu-i18n icu-uc cairo-ft)
PDF_CFLAGS=$(pkg-config --cflags cairo-pdf)
PNG_CFLAGS=$(pkg-config --cflags libpng)
ICU_CFLAGS=$(pkg-config --cflags icu-i18n icu-uc)
XML_CFLAGS=$(pkg-config --cflags libxml-2.0)
SAN="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
WARN="-Wall -Wextra"

cd "$root/compat"
cpp_srcs=(loader.cpp preflight.cpp lifecycle.cpp tls.cpp libsystem_extra.cpp posix_abi.cpp common_libs.cpp
          threading.cpp cxx_abi.cpp unwind_macho.cpp objc_rt.cpp coretext_min.cpp cg_extra.cpp
          cf_extra.cpp cf_runloop_min.cpp foundation_min.cpp crypto_extra.cpp md2_compat.cpp
          macho_exports.cpp macho_path.cpp bindings.cpp)
c_srcs=(vimage.c vimage_converter.c cf_object.c cf_type.c cfarray.c cfdictionary.c cfnumber.c cfuuid.c
        cfdate.c cftimezone.c cfdata.c cfstring.c cfstring_find.c cfurl.c coregraphics.c cgcolor.c
        cggeometry.c cggeometry_dict.c cgaffine.c cgcontext.c cgcontext_path.c cgpath.c cgpath_stroke.c
        cgbitmap.c cgcontext_clip.c cggradient.c cgpng.c cg_jpeg.c blocks_runtime/runtime.c blocks_runtime/data.c)

pids=()
for f in "${cpp_srcs[@]}"; do
    [[ -f $f ]] || continue
    base=${f%.cpp}
    extra=""
    case $f in
        coretext_min.cpp) extra="$CT_CFLAGS -I." ;;
        cg_extra.cpp) extra="$PDF_CFLAGS -I." ;;
        cf_extra.cpp) extra="$XML_CFLAGS $ICU_CFLAGS -I." ;;
        common_libs.cpp) extra="$XML_CFLAGS -Wno-deprecated-declarations" ;;
        *) extra="-I." ;;
    esac
    clang++ $SAN $WARN $LLVM_CXXFLAGS -fexceptions -I. -Iblocks_runtime $extra -c "$f" -o "$obj/$base.o" &
    pids+=($!)
    while (( $(jobs -r | wc -l) >= 4 )); do wait -n; done
done
for f in "${c_srcs[@]}"; do
    [[ -f $f ]] || continue
    base=$(basename "${f%.c}")
    sub=$(dirname "$f")
    if [[ $sub == blocks_runtime ]]; then base="blk_$base"; else base=$(basename "$f" .c); fi
    [[ $f == blocks_runtime/* ]] && base=$(echo "$f" | tr '/' '_')
    extra=""
    case $f in
        cgpng.c) extra="$PNG_CFLAGS" ;;
        cfstring_find.c|cftimezone.c) extra="$ICU_CFLAGS" ;;
        cgcontext.c|cgcontext_path.c|cgpath.c|cgcontext_clip.c|cgbitmap.c|cggradient.c) extra="$PDF_CFLAGS" ;;
        blocks_runtime/runtime.c) extra="-Iblocks_runtime -Wno-unused-function -Wno-unused-but-set-global -Wno-unused-parameter" ;;
    esac
    clang $SAN $WARN -std=c11 -pthread -I. -Iinclude -Iblocks_runtime $extra -c "$f" -o "$obj/${base}_c.o" &
    pids+=($!)
    while (( $(jobs -r | wc -l) >= 4 )); do wait -n; done
done
for p in "${pids[@]}"; do wait "$p"; done

mapfile -t objs < <(find "$obj" -maxdepth 1 -name '*.o' | sort)
LLVM_LIBS=$(llvm-config --ldflags --libs object --system-libs)
HOST_LIBS="$(pkg-config --libs cairo-pdf libpng icu-i18n icu-uc libxml-2.0 fontconfig freetype2 harfbuzz cairo-ft) -lz -lsqlite3 -ljpeg -lcrypto -lm -pthread"

clang++ $SAN -I. "$root/tests/compat/host/loader_asan.cpp" "${objs[@]}" \
    $LLVM_LIBS $HOST_LIBS -o "$out_parent/loader_asan"
echo "Built $out_parent/loader_asan"

# Self-built guest with exported side-effect counter, TLS and terminators via cxa_atexit.
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat > "$work/g.c" <<'EOF'
extern int printf(const char *, ...);
extern int __cxa_atexit(void (*)(void *), void *, void *);
int g_init_ran = 0;
__thread int tls_v = 21;
static void dt(void *p) { (void)p; }
__attribute__((constructor)) static void c1(void) { g_init_ran = 99; tls_v += 1; __cxa_atexit(dt, 0, 0); }
int main(void) { return (g_init_ran == 99 && tls_v == 22) ? 37 : 2; }
EOF
clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding "$work/g.c" "$root/tests/compat/libSystem.tbd" -o "$work/guest"
export ASAN_OPTIONS=detect_leaks=1:halt_on_error=1
export UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
( cd "$work" && timeout 30 "$out_parent/loader_asan" preflight "$work/guest" </dev/null )
( cd "$work" && timeout 30 "$out_parent/loader_asan" exec "$work/guest" 37 </dev/null )
echo "ASAN_LOADER_RUNS_OK"
