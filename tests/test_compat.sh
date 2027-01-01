#!/usr/bin/env bash
# Build real Mach-O executables without an Apple SDK, Darling, Office or X11.
set -euo pipefail
cd "$(dirname "$0")/.."
make -s -C compat "$@"
runner=$PWD/build/compat/macho-run
work=$(mktemp -d)
work=$(realpath "$work")
trap 'rm -rf "$work"' EXIT
sdk=tests/compat
for tool in pdfinfo pdftoppm pdftocairo; do
    command -v "$tool" >/dev/null || { echo "Missing $tool (Poppler utilities)" >&2; exit 1; }
done
python3 -c 'from PIL import Image' || { echo "Missing Python Pillow" >&2; exit 1; }
cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
    -fstack-protector-strong -Icompat/include -I"$sdk/include" -L"$sdk")

run() {
    local name=$1 expected_rc=$2 expected_text=$3 rc=0
    shift 3
    timeout 10 "$runner" "$@" </dev/null > "$work/result" 2>&1 || rc=$?
    if [[ $rc != "$expected_rc" ]] || ! grep -Fq "$expected_text" "$work/result"; then
        cat "$work/result" >&2
        echo "FAIL $name rc=$rc (expected $expected_rc and '$expected_text')" >&2
        exit 1
    fi
    echo "PASS $name"
}

"${cc[@]}" tests/guest/hello.c -lSystem -o "$work/hello"
"${cc[@]}" tests/m8/madvise_dontneed_test.c -lSystem -o "$work/madvise"
"${cc[@]}" tests/m4/vimage_ops_test.c "$sdk/Accelerate.tbd" -lSystem -o "$work/vimage"
"${cc[@]}" tests/compat/vimage_edges.c -lSystem "$sdk/Accelerate.tbd" -o "$work/edges"
"${cc[@]}" tests/compat/vimage_converter.c -lSystem "$sdk/Accelerate.tbd" -o "$work/converter"
"${cc[@]}" "$sdk/cgimage.c" -lSystem "$sdk/CoreGraphics.tbd" -o "$work/cgimage"
"${cc[@]}" "$sdk/cgimage_crop.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" \
    "$sdk/Accelerate.tbd" -o "$work/cgimage_crop"
"${cc[@]}" "$sdk/cgprovider_file.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" \
    "$sdk/Accelerate.tbd" -o "$work/cgprovider_file"
"${cc[@]}" "$sdk/cfurl.c" -lSystem "$sdk/CoreFoundation.tbd" "$sdk/CoreGraphics.tbd" -o "$work/cfurl"
"${cc[@]}" "$sdk/cfurl_components.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfurl_components"
"${cc[@]}" -O2 "$sdk/cfarray.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfarray"
"${cc[@]}" "$sdk/cfarray_edges.c" -lSystem "$sdk/CoreFoundation.tbd" "$sdk/CoreGraphics.tbd" -o "$work/cfarray_edges"
"${cc[@]}" -O2 "$sdk/cfdictionary.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfdictionary"
"${cc[@]}" "$sdk/cfdictionary_edges.c" -lSystem "$sdk/CoreFoundation.tbd" "$sdk/CoreGraphics.tbd" -o "$work/cfdictionary_edges"
"${cc[@]}" -O2 "$sdk/cfnumber.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfnumber"
"${cc[@]}" "$sdk/cfnumber_edges.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfnumber_edges"
"${cc[@]}" -O2 "$sdk/cfuuid.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfuuid"
"${cc[@]}" "$sdk/cfuuid_edges.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfuuid_edges"
"${cc[@]}" -O2 "$sdk/cfdate.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfdate"
"${cc[@]}" "$sdk/cfdate_edges.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfdate_edges"
"${cc[@]}" -O2 "$sdk/cftimezone.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cftimezone"
"${cc[@]}" "$sdk/cftimezone_edges.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cftimezone_edges"
"${cc[@]}" -O2 "$sdk/cfstring.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfstring"
"${cc[@]}" -O2 "$sdk/cfstring_bytes.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfstring_bytes"
"${cc[@]}" -O2 "$sdk/cfstring_pascal.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfstring_pascal"
"${cc[@]}" -O2 "$sdk/cfstring_external.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfstring_external"
"${cc[@]}" -O2 "$sdk/cfstring_find.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfstring_find"
"${cc[@]}" -O2 "$sdk/cfstring_fields.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfstring_fields"
"${cc[@]}" -O2 "$sdk/cfstring_compare.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfstring_compare"
"${cc[@]}" -O2 "$sdk/cfstring_number.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfstring_number"
"${cc[@]}" "$sdk/cfstring_edges.c" -lSystem "$sdk/CoreFoundation.tbd" "$sdk/CoreGraphics.tbd" -o "$work/cfstring_edges"
"${cc[@]}" "$sdk/cgprovider_sequential.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" \
    "$sdk/Accelerate.tbd" -o "$work/cgprovider_sequential"
"${cc[@]}" "$sdk/cgpng.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" \
    "$sdk/Accelerate.tbd" -o "$work/cgpng"
"${cc[@]}" "$sdk/cgconsumer.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cgconsumer"
"${cc[@]}" "$sdk/cgpdfcontext.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cgpdf"
"${cc[@]}" "$sdk/cgstate.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cgstate"
"${cc[@]}" "$sdk/cggeometry.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cggeometry"
"${cc[@]}" -O2 "$sdk/cggeometry_dict.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cggeometry_dict"
"${cc[@]}" "$sdk/cgcolor.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cgcolor"
"${cc[@]}" "$sdk/cggradient.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cggradient"
"${cc[@]}" "$sdk/cgpath.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cgpath"
"${cc[@]}" -O2 "$sdk/cgpath_object.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" \
    -o "$work/cgpath_object"
"${cc[@]}" "$sdk/cgclip.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" -o "$work/cgclip"
"${cc[@]}" "$sdk/cgbitmap.c" -lSystem "$sdk/CoreGraphics.tbd" "$sdk/CoreFoundation.tbd" \
    "$sdk/Accelerate.tbd" -o "$work/cgbitmap"
"${cc[@]}" "$sdk/cfdata.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfdata"
"${cc[@]}" "$sdk/cfdata_mutable.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfdata_mutable"
"${cc[@]}" "$sdk/cfdata_growth.c" -lSystem "$sdk/CoreFoundation.tbd" -o "$work/cfdata_growth"
"${cc[@]}" "$sdk/cfdata_provider.c" -lSystem "$sdk/CoreFoundation.tbd" "$sdk/CoreGraphics.tbd" \
    "$sdk/Accelerate.tbd" -o "$work/cfdata_provider"
"${cc[@]}" "$sdk/vimage_cgimage.c" -lSystem "$sdk/Accelerate.tbd" "$sdk/CoreGraphics.tbd" -o "$work/vimage_cgimage"
"${cc[@]}" tests/compat/entry.c -lSystem -o "$work/entry"
"${cc[@]}" tests/compat/host/libextra_guest.c -lSystem -o "$work/libextra_guest"
run hello 0 HELLO_MACHO_OK "$work/hello"
run madvise 0 'PASS: madvise_dontneed_test' "$work/madvise"
run vimage 0 'VIMAGE_OPS_TEST_OK fails=0' "$work/vimage"
run vimage_edges 0 VIMAGE_EDGES_OK "$work/edges"
run vimage_converter 0 VIMAGE_CONVERTER_OK "$work/converter"
run cgimage 0 CGIMAGE_OK "$work/cgimage"
run cgimage_crop 0 CGIMAGE_CROP_OK "$work/cgimage_crop"
run cfurl_components 0 CFURL_COMPONENTS_OK "$work/cfurl_components"
run cfarray 0 CFARRAY_OK "$work/cfarray"
run cfarray_edges 0 CFARRAY_EDGES_OK "$work/cfarray_edges"
run cfdictionary 0 CFDICTIONARY_OK "$work/cfdictionary"
run cfdictionary_edges 0 CFDICTIONARY_EDGES_OK "$work/cfdictionary_edges"
run cfnumber 0 CFNUMBER_OK "$work/cfnumber"
run cfnumber_edges 0 CFNUMBER_EDGES_OK "$work/cfnumber_edges"
run cfuuid 0 CFUUID_OK "$work/cfuuid"
run cfuuid_edges 0 CFUUID_EDGES_OK "$work/cfuuid_edges"
run cfdate 0 CFDATE_OK "$work/cfdate"
run cfdate_edges 0 CFDATE_EDGES_OK "$work/cfdate_edges"
run cftimezone 0 CFTIMEZONE_OK "$work/cftimezone"
run cftimezone_edges 0 CFTIMEZONE_EDGES_OK "$work/cftimezone_edges"
run cfstring 0 CFSTRING_OK "$work/cfstring"
run cfstring_bytes 0 CFSTRING_BYTES_OK "$work/cfstring_bytes"
run cfstring_pascal 0 CFSTRING_PASCAL_OK "$work/cfstring_pascal"
run cfstring_external 0 CFSTRING_EXTERNAL_OK "$work/cfstring_external"
run cfstring_find 0 CFSTRING_FIND_OK "$work/cfstring_find"
run cfstring_fields 0 CFSTRING_FIELDS_OK "$work/cfstring_fields"
run cfstring_compare 0 CFSTRING_COMPARE_OK "$work/cfstring_compare"
run cfstring_number 0 CFSTRING_NUMBER_OK "$work/cfstring_number"
run cfstring_edges 0 CFSTRING_EDGES_OK "$work/cfstring_edges"
python3 "$sdk/image_fixtures.py" "$work"
(
    cd "$work"
    run cgprovider_file 0 CGPROVIDER_FILE_OK "$work/cgprovider_file" "$work/图像 #1.rgba"
    run cfurl 0 CFURL_OK "$work/cfurl"
    run cgprovider_sequential 0 CGPROVIDER_SEQUENTIAL_OK "$work/cgprovider_sequential"
    run cgpng 0 CGPNG_OK "$work/cgpng"
)
run cgconsumer 0 CGCONSUMER_OK "$work/cgconsumer"
run cgpdfcontext 0 CGPDFCONTEXT_OK "$work/cgpdf"
for mode in data callback; do
    timeout 10 "$runner" "$work/cgpdf" "$mode" </dev/null > "$work/$mode.pdf"
done
run cgstate 0 CGSTATE_OK "$work/cgstate"
run cggeometry 0 CGGEOMETRY_OK "$work/cggeometry"
run cggeometry_dict 0 CGGEOMETRY_DICT_OK "$work/cggeometry_dict"
for mode in state invalid; do
    timeout 10 "$runner" "$work/cgstate" "$mode" </dev/null > "$work/$mode.pdf"
done
run cgbitmap 0 CGBITMAP_OK "$work/cgbitmap"
timeout 10 "$runner" "$work/cgbitmap" images </dev/null > "$work/images.pdf"
run cgpath 0 CGPATH_OK "$work/cgpath"
timeout 10 "$runner" "$work/cgpath" paths </dev/null > "$work/paths.pdf"
run cgpath_object 0 CGPATH_OBJECT_OK "$work/cgpath_object"
timeout 10 "$runner" "$work/cgpath_object" reusable </dev/null > "$work/reusable.pdf"
run cgclip 0 CGCLIP_OK "$work/cgclip"
timeout 10 "$runner" "$work/cgclip" clips </dev/null > "$work/clips.pdf"
run cgcolor 0 CGCOLOR_OK "$work/cgcolor"
timeout 10 "$runner" "$work/cgcolor" colors </dev/null > "$work/colors.pdf"
run cggradient 0 CGGRADIENT_OK "$work/cggradient"
timeout 10 "$runner" "$work/cggradient" gradients </dev/null > "$work/gradients.pdf"
python3 "$sdk/check_pdf.py" "$work/data.pdf" "$work/callback.pdf" "$work/state.pdf" \
    "$work/invalid.pdf" "$work/images.pdf" "$work/paths.pdf" "$work/clips.pdf" "$work/colors.pdf" \
    "$work/gradients.pdf" "$work/reusable.pdf"
run cfdata 0 CFDATA_OK "$work/cfdata"
run cfdata_mutable 0 CFDATA_MUTABLE_OK "$work/cfdata_mutable"
run cfdata_growth 0 'CFDATA_GROWTH failures=0' "$work/cfdata_growth"
run cfdata_provider 0 CFDATA_PROVIDER_OK "$work/cfdata_provider"
run vimage_cgimage 0 VIMAGE_CGIMAGE_OK "$work/vimage_cgimage"
run entry_rebase_weak 37 'ENTRY_OK rebased' "$work/entry" '文档 #1'

# Test the private writer and allocation failures without exposing hooks to Mach-O.
hostcc=(clang -std=c11 -Wall -Wextra -Werror -pthread -Icompat -Icompat/include
        compat/cfdata.c compat/cf_object.c compat/cfnumber.c compat/cfstring.c compat/cfurl.c
        compat/coregraphics.c compat/cgcolor.c compat/cggeometry.c)
"${hostcc[@]}" "$sdk/cgconsumer_write.c" -lm -o "$work/cgconsumer_write"
timeout 10 "$work/cgconsumer_write" </dev/null
read -ra host_flags <<< "$("${PKG_CONFIG:-pkg-config}" --cflags --libs cairo-pdf libpng icu-i18n icu-uc)"
"${hostcc[@]}" "$sdk/cfdata_alloc.c" compat/cfarray.c compat/cfdictionary.c compat/cf_type.c compat/cfuuid.c \
    compat/cfdate.c compat/cftimezone.c compat/cfstring_find.c compat/cggeometry_dict.c compat/cgcontext.c compat/cgcontext_path.c \
    compat/cgpath.c compat/cgpath_stroke.c compat/cgbitmap.c \
    compat/cgcontext_clip.c compat/cgaffine.c compat/cggradient.c compat/cgpng.c "${host_flags[@]}" -lm \
    -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=read,--wrap=getrandom,--wrap=timespec_get \
    -Wl,--wrap=cairo_image_surface_create,--wrap=cairo_copy_path,--wrap=cairo_copy_path_flat \
    -o "$work/cfdata_alloc"
(cd "$work" && timeout 10 ./cfdata_alloc </dev/null)

# An unavailable weak symbol must be null, but the same strong import must
# prevent entry even when main would never take the branch that calls it.
cat > "$work/missing.c" <<'C'
extern int optional(void);
int main(int argc, char **argv) { return argc > 1 ? optional() : 0; }
C
"${cc[@]}" "$work/missing.c" -lSystem -o "$work/missing"
run missing_strong 126 'missing import: /usr/lib/libSystem.B.dylib _optional' "$work/missing"
sed 's|/usr/lib/libSystem.B.dylib|/usr/lib/libOther.dylib|' "$sdk/libSystem.tbd" > "$work/other.tbd"
"${cc[@]}" tests/guest/hello.c "$work/other.tbd" -o "$work/other"
run wrong_library 126 'unsupported library: /usr/lib/libOther.dylib' "$work/other"
# A PIE has a non-zero preferred base. Both formats must call both entries in table order.
cat > "$work/init.c" <<'C'
#include <stdio.h>
static int state;
__attribute__((constructor)) static void first(void) { state = state * 10 + 1; }
__attribute__((constructor)) static void second(void) { state = state * 10 + 2; }
int main(void) { printf("INIT %d\n", state); return state != 12; }
C
"${cc[@]}" "$work/init.c" -lSystem -o "$work/init"
run main_initializers 0 'INIT 12' "$work/init"
"${cc[@]}" "$work/init.c" -Wl,-init_offsets -lSystem -o "$work/offsets"
run main_init_offsets 0 'INIT 12' "$work/offsets"
"${cc[@]}" tests/guest/hello.c -Wl,-platform_version,macos,12.0,12.0 -Wl,-fixup_chains -lSystem -o "$work/chained"
run chained_fixups 126 'chained fixups are unsupported' "$work/chained"
run not_macho 126 'expected a thin x86_64 Mach-O' "$runner"

python3 - "$work" <<'PY'
from pathlib import Path
import struct
import sys

work = Path(sys.argv[1])
original = (work / "hello").read_bytes()
offset = 32
for _ in range(struct.unpack_from("<I", original, 16)[0]):
    cmd, size = struct.unpack_from("<II", original, offset)
    data = bytearray(original)
    if cmd == 0x80000028:  # LC_MAIN
        struct.pack_into("<Q", data, offset + 8, len(data) + 1)
        (work / "bad-entry").write_bytes(data)
    if cmd == 0x19 and data[offset + 8:offset + 15] == b"__TEXT\0":
        struct.pack_into("<I", data, offset + 60, 7)
        (work / "rwx").write_bytes(data)
    offset += size
PY
run invalid_entry 126 'LC_MAIN outside executable text' "$work/bad-entry"
run writable_text 126 'invalid segment permissions' "$work/rwx"

python3 tools/compat_imports.py "$work/vimage" "$work/edges" "$work/converter" \
    "$work/cgimage" "$work/cgimage_crop" "$work/cgconsumer" "$work/cgpdf" "$work/cgstate" "$work/vimage_cgimage" \
    "$work/cfdata" "$work/cfdata_provider" "$work/cgbitmap" "$work/cgpath" "$work/cgpath_object" "$work/cgclip" "$work/cggeometry" \
    "$work/cgcolor" "$work/cggradient" "$work/cfdata_mutable" "$work/cfdata_growth" "$work/cgprovider_file" \
    "$work/cgprovider_sequential" "$work/cgpng" "$work/cfurl" "$work/cfurl_components" \
    "$work/cfarray" "$work/cfarray_edges" "$work/cfdictionary" "$work/cfdictionary_edges" \
    "$work/cfnumber" "$work/cfnumber_edges" "$work/cfuuid" "$work/cfuuid_edges" "$work/cfdate" "$work/cfdate_edges" \
    "$work/cftimezone" "$work/cftimezone_edges" "$work/cggeometry_dict" \
    "$work/cfstring" "$work/cfstring_bytes" "$work/cfstring_pascal" \
    "$work/cfstring_external" "$work/cfstring_find" "$work/cfstring_fields" "$work/cfstring_compare" \
    "$work/cfstring_number" "$work/cfstring_edges" \
    "$work/entry" "$work/missing" > "$work/imports"
grep -q $'/Accelerate\t12\t12\t0\t0$' "$work/imports"
grep -q $'/CoreGraphics\t223\t223\t0\t0$' "$work/imports"
grep -q $'/CoreFoundation\t164\t164\t0\t0$' "$work/imports"
grep -q $'libSystem.B.dylib\t[0-9]*\t[0-9]*\t1\t0$' "$work/imports"
python3 tools/compat_imports.py --library libSystem.B.dylib "$work/entry" > "$work/symbols"
grep -q $'\t_optional\tweak\tmissing$' "$work/symbols"
echo 'PASS compat_imports'
cat > "$work/ldyld_stub.cpp" <<'CPP'
namespace guest_macho { const void *loaded_dyld_image_header(unsigned int) { return nullptr; } }
CPP
ROOT_DIR=$(pwd -P)
clang++ -std=c++17 -O2 -Wall -Wextra -I"$ROOT_DIR/compat" -pthread     "$ROOT_DIR/tests/compat/host/libextra_stress.cpp" "$ROOT_DIR/compat/libsystem_extra.cpp" "$work/ldyld_stub.cpp"     -o "$work/libextra_stress"
timeout 20 "$work/libextra_stress" </dev/null > "$work/libextra_stress.out"
grep -Fq 'LIBEXTRA_STRESS_OK' "$work/libextra_stress.out" || { cat "$work/libextra_stress.out"; exit 1; }
echo 'PASS host_libextra_stress'
run libextra_guest 0 LIBEXTRA_GUEST_OK "$work/libextra_guest"
bash "$sdk/dylib/run.sh" "$runner"
bash "$sdk/lifecycle/run.sh" "$runner"
bash "$sdk/tls/run.sh" "$runner"
COMPAT_SRC_DIR="$PWD/compat" COMPAT_PREFLIGHT_OBJ_DIR="$(dirname "$runner")" bash "$sdk/preflight/run.sh" "$runner"
bash "$sdk/posix/run.sh" "$runner"
bash "$sdk/commonlib/run.sh" "$runner"
bash "$sdk/cxx/run.sh" "$runner"
bash "$sdk/unwind/run.sh" "$runner"
bash "$sdk/thread/run.sh" "$runner"
bash "$sdk/cgextra/run.sh" "$runner"
bash "$sdk/objc/run.sh" "$runner"
bash "$sdk/foundation/run.sh" "$runner"
bash "$sdk/coretext/run.sh" "$runner"
bash "$sdk/cfextra/run.sh" "$runner"
bash "$sdk/cfrunloop/run.sh" "$runner"
bash "$sdk/cryptoextra/run.sh" "$runner"
bash "$sdk/md2/run.sh" "$runner"
echo 'COMPAT_RESULT PASS'
