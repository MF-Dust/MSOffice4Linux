#!/usr/bin/env bash
# D20 CoreText guest test runner. Usage: run.sh [path-to-macho-run]
# Optional env: CT_LOG_DIR=<dir> copies render summary JSON and logs there.
set -uo pipefail

root=$(cd "$(dirname "$0")/../../.." && pwd -P)
runner=${1:-$root/build/compat/macho-run}
if [[ ! -x $runner ]]; then
    echo "FAIL coretext_runner_missing: $runner" >&2
    exit 1
fi
runner=$(cd "$(dirname "$runner")" && pwd -P)/$(basename "$runner")

for tool in clang llvm-nm fc-match fc-list pdfinfo pdftoppm python3; do
    if ! command -v "$tool" >/dev/null; then
        echo "FAIL coretext_missing_tool_$tool" >&2
        exit 1
    fi
done

ulimit -c 0
work=$(mktemp -d "${TMPDIR:-/tmp}/coretext-test-XXXXXXXX")
trap 'rm -rf "$work"' EXIT

# Pick a Latin font that genuinely lacks U+4E2D so glyph-missing assertions are meaningful.
latin_family=""
for candidate in "Liberation Sans" "DejaVu Sans"; do
    if [[ -z $(fc-list "$candidate:charset=4e2d" family | head -1) ]]; then
        resolved=$(fc-match -f '%{family[0]}' "$candidate" 2>/dev/null | head -1)
        if [[ -n $resolved ]]; then
            latin_family=$resolved
            break
        fi
    fi
done
if [[ -z $latin_family ]]; then
    latin_family=${CT_LATIN_FAMILY:-sans-serif}
fi
export LC_ALL=C

echo "CoreText runner: $runner"
fc-match -f 'Latin resolved: family=%{family} fullname=%{fullname} file=%{file} index=%{index} fontversion=%{fontversion}\n' "$latin_family"
fc-match -f 'CJK fallback resolved: family=%{family} fullname=%{fullname} file=%{file} index=%{index} fontversion=%{fontversion}\n' ':charset=4e2d'

passed=0
failed=0
record_pass() { passed=$((passed + 1)); echo "PASS coretext_$1"; }
record_fail() { failed=$((failed + 1)); echo "FAIL coretext_$1"; }

# Verify CoreText and CFAttributedString exports are bound under exact install names.
exports_file="$work/exports.txt"
if "$runner" --exports > "$exports_file" 2>/dev/null; then
    if python3 - "$exports_file" "$root/tests/compat/coretext/CoreText.tbd" <<'PY'
import re, sys
exports = set()
for line in open(sys.argv[1]):
    parts = line.rstrip("\n").split("\t")
    if len(parts) == 2:
        exports.add((parts[0], parts[1]))
ct_lib = "/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText"
cf_lib = "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation"
tbd = open(sys.argv[2]).read()
syms = re.findall(r"(?<![A-Za-z0-9])_[A-Za-z0-9_]+", tbd)
missing = [s for s in syms if (ct_lib, s) not in exports]
cf_attr_syms = ["_CFAttributedString" + n for n in ["GetTypeID", "Create", "CreateWithSubstring", "CreateCopy", "GetString", "GetLength", "GetAttributes", "GetAttribute", "GetAttributesAndLongestEffectiveRange", "GetAttributeAndLongestEffectiveRange", "CreateMutable", "CreateMutableCopy", "ReplaceString", "SetAttributes", "SetAttribute", "AddAttribute", "RemoveAttribute"]]
missing_cf = [s for s in cf_attr_syms if (cf_lib, s) not in exports]
if missing or missing_cf or len(syms) < 70:
    print("missing exports:", missing[:5], missing_cf)
    sys.exit(1)
PY
    then
        record_pass exports
    else
        record_fail exports
    fi
else
    record_fail exports
fi

# Compile Mach-O guest against CoreText.tbd + CoreFoundationExtra.tbd (never both CF tbd files).
guest_bin="$work/coretext_test"
if clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding \
    -fstack-protector-strong -std=c11 -Wall -Wextra -Werror \
    -I"$root/tests/compat/coretext/include" -I"$root/compat/include" \
    -I"$root/tests/compat/include" -L"$root/tests/compat" \
    "$root/tests/compat/coretext/coretext_test.c" \
    "$root/tests/compat/coretext/CoreText.tbd" \
    "$root/tests/compat/coretext/CoreFoundationExtra.tbd" \
    "$root/tests/compat/CoreGraphics.tbd" -lSystem -o "$guest_bin" 2>"$work/compile.err"; then
    echo "Guest compiled cleanly (-Wall -Wextra -Werror)."
else
    cat "$work/compile.err" >&2
    echo "FAIL coretext_guest_compile" >&2
    exit 1
fi

run_mode() {
    local name=$1 mode=$2 expected=$3 out="$work/out_$1" err="$work/err_$1" rc=0
    (cd "$work" && timeout 10 "$runner" "$guest_bin" "$mode" "$latin_family" </dev/null >"$out" 2>"$err") || rc=$?
    if [[ $rc == 0 ]] && grep -Fq "$expected" "$out"; then
        record_pass "$name"
    else
        record_fail "$name"
        echo "  rc=$rc (expected 0 and '$expected')" >&2
        tail -20 "$err" "$out" 2>/dev/null | sed 's/^/  /' >&2
    fi
}

run_mode font font "CT_OK font"
run_mode metrics metrics "CT_OK metrics"
run_mode fallback fallback "CT_OK fallback"
run_mode clusters clusters "CT_OK clusters"
run_mode breaks breaks "CT_OK breaks"
run_mode attrs attrs "CT_OK attrs"
run_mode repeat repeat "repeat glyphruns="

# Two independent runner invocations must produce byte-identical layout summaries.
rc1=0; rc2=0
(cd "$work" && timeout 10 "$runner" "$guest_bin" repeat "$latin_family" </dev/null >"$work/rep1" 2>"$work/rep1.err") || rc1=$?
(cd "$work" && timeout 10 "$runner" "$guest_bin" repeat "$latin_family" </dev/null >"$work/rep2" 2>"$work/rep2.err") || rc2=$?
if [[ $rc1 == 0 && $rc2 == 0 ]] && cmp -s "$work/rep1" "$work/rep2"; then
    record_pass repeat_run
else
    record_fail repeat_run
    echo "  repeat outputs differ or rc nonzero ($rc1/$rc2)" >&2
fi

# Bitmap output (pure gray pixels on stdout; guest logs line count to stderr).
rc_b=0
(cd "$work" && timeout 10 "$runner" "$guest_bin" bitmap "$latin_family" </dev/null >"$work/screen.gray" 2>"$work/bitmap.err") || rc_b=$?
if [[ $rc_b == 0 ]] && head -c 13 "$work/screen.gray" | grep -aq "^GRAY 250 110$"; then
    record_pass bitmap
else
    record_fail bitmap
    cat "$work/bitmap.err" >&2
fi

# Vector PDF output rendered by Poppler at 72 dpi and compared to the screen bitmap.
rc_p=0
(cd "$work" && timeout 10 "$runner" "$guest_bin" pdf "$latin_family" </dev/null >"$work/ct.pdf" 2>"$work/pdf.err") || rc_p=$?
if [[ $rc_p != 0 ]]; then
    record_fail pdf
    cat "$work/pdf.err" >&2
else
    summary_json="$work/render-summary.json"
    if metrics_out=$(python3 -B "$root/tests/compat/coretext/check_render.py" \
        "$work/screen.gray" "$work/ct.pdf" "$summary_json" 2>"$work/render.err"); then
        echo "$metrics_out"
        record_pass pdf
    else
        cat "$work/render.err" >&2
        record_fail pdf
    fi
fi

grep -h "FALLBACK_FONT_INFO" "$work"/err_* 2>/dev/null || true

if [[ -n ${CT_LOG_DIR:-} ]]; then
    mkdir -p "$CT_LOG_DIR"
    cp -f "$work"/render-summary.json "$work"/exports.txt "$work"/bitmap.err "$work"/err_fallback "$CT_LOG_DIR/" 2>/dev/null || true
fi

echo "CORETEXT_SUMMARY passed=$passed failed=$failed runner=$runner latin_family=$latin_family"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
