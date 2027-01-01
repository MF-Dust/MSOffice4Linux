#!/usr/bin/env bash
# D19 cgextra isolated verification. Usage: run.sh [macho-run path]
set -uo pipefail

here=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$here/../../.." && pwd -P)
runner=${1:-"$root/build/compat/macho-run"}
if [[ ! -x $runner ]]; then
    echo "runner not executable: $runner" >&2
    exit 1
fi
runner=$(cd "$(dirname "$runner")" && pwd -P)/$(basename "$runner")

log_dir=${CGEXTRA_LOG_DIR:-"$root/logs/cgextra-diffs/$(basename "$(dirname "$runner")")"}
mkdir -p "$log_dir"

work=$(mktemp -d "${TMPDIR:-/tmp}/cgextra-test.XXXXXX")
work=$(realpath "$work")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/home" "$work/tmp" "$work/run" "$work/fixtures"

passed=0
failed=0

# Compile a real Mach-O guest linking only our extra CoreGraphics tbd (not the
# stock CoreGraphics.tbd), stock CoreFoundation.tbd and libSystem.tbd.
if clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding \
    -fstack-protector-strong -I"$root/compat/include" -I"$root/tests/compat/include" \
    "$here/cgextra_guest.c" \
    "$here/CoreGraphicsExtra.tbd" \
    "$root/tests/compat/CoreFoundation.tbd" \
    "$root/tests/compat/libSystem.tbd" \
    -o "$work/cgextra_guest" >"$work/compile.log" 2>&1; then
    echo "compiled guest: $work/cgextra_guest"
else
    cat "$work/compile.log" >&2
    echo "FAIL cgextra_compile_guest"
    failed=$((failed + 1))
fi

# Verify static import resolution and .tbd integrity (no unbound strong imports,
# .tbd deduplicated and superset of stock CoreGraphics.tbd).
if [[ -f $work/cgextra_guest ]]; then
    if python3 "$root/tools/compat_imports.py" --runner "$runner" "$work/cgextra_guest" >"$work/imports.tsv" 2>"$work/imports.err" \
        && python3 - "$work/imports.tsv" "$here/CoreGraphicsExtra.tbd" "$root/tests/compat/CoreGraphics.tbd" <<'PY'
import re, sys
from pathlib import Path

lines = Path(sys.argv[1]).read_text().splitlines()
checked = 0
for line in lines:
    cols = line.split("\t")
    if len(cols) == 5 and cols[0] != "library":
        if int(cols[3]) != 0:
            raise SystemExit(f"unbound strong imports in {cols[0]}: {line}")
        if cols[0].endswith("CoreGraphics") or cols[0].endswith("CoreFoundation") or cols[0].endswith("libSystem.B.dylib"):
            checked += 1
            print(f"imports {cols[0]}: strong={cols[1]} bound={cols[2]} missing_strong={cols[3]}")
if not checked:
    raise SystemExit("no expected library rows in compat_imports output")

new_text = Path(sys.argv[2]).read_text()
old_text = Path(sys.argv[3]).read_text()
def syms(text):
    block = text.split("symbols: [", 1)[1].rsplit("]", 1)[0]
    return re.findall(r"_\w+", block)
old_syms = set(syms(old_text))
new_syms = syms(new_text)
if len(new_syms) != len(set(new_syms)):
    raise SystemExit("duplicate symbols in CoreGraphicsExtra.tbd")
missing = old_syms - set(new_syms)
if missing:
    raise SystemExit(f"CoreGraphicsExtra.tbd lost {len(missing)} stock symbols: {sorted(missing)[:5]}")
print(f"tbd check ok: stock={len(old_syms)} total={len(set(new_syms))} extra={len(set(new_syms)-old_syms)}")
PY
    then
        passed=$((passed + 1))
        echo "PASS cgextra_imports_tbd"
    else
        cat "$work/imports.err" >&2
        cat "$work/imports.tsv" >&2
        echo "FAIL cgextra_imports_tbd"
        failed=$((failed + 1))
    fi
fi

if ! python3 "$here/fixtures_and_checks.py" fixtures "$work/fixtures" >"$work/fixtures.log" 2>&1; then
    cat "$work/fixtures.log" >&2
    echo "FAIL cgextra_fixtures"
    failed=$((failed + 1))
fi

f="$work/fixtures"
guest_rc=0
if [[ -f $work/cgextra_guest ]]; then
    (
        cd "$work/run" || exit 99
        ulimit -c 0
        HOME="$work/home" TMPDIR="$work/tmp" LC_ALL=C \
            timeout 10 "$runner" "$work/cgextra_guest" \
            "$f/blocks.jpg" "$f/gray.jpg" "$f/cmyk.jpg" "$f/small.jpg" \
            "$f/garbage.bin" "$f/empty.jpg" "$f/fixture.png" \
            "$work/run/out.pdf" "$work/run/bad.pdf" "$work/run" \
            </dev/null >"$work/guest.out" 2>"$work/guest.err"
    ) || guest_rc=$?

    python3 "$here/fixtures_and_checks.py" clean "$work/guest.out" "$work/guest.clean.txt"
    cat "$work/guest.clean.txt"
    if [[ -s $work/guest.err ]]; then
        echo "--- guest stderr ---" >&2
        cat "$work/guest.err" >&2
    fi

    summary=$(grep -E '^CGEXTRA_GUEST_SUMMARY passed=[0-9]+ failed=[0-9]+$' "$work/guest.clean.txt" || true)
    pass_lines=$(grep -c '^PASS cgextra_' "$work/guest.clean.txt" || true)
    if [[ -n $summary ]]; then
        g_pass=${summary#CGEXTRA_GUEST_SUMMARY passed=}
        g_pass=${g_pass%% failed=*}
        g_fail=${summary##*failed=}
        if [[ $g_pass -ne $pass_lines ]]; then
            echo "guest PASS line count ($pass_lines) != summary ($g_pass)" >&2
            g_fail=$((g_fail + 1))
        fi
        passed=$((passed + g_pass))
        failed=$((failed + g_fail))
    else
        echo "missing guest summary line" >&2
        failed=$((failed + 1))
    fi
    if [[ $guest_rc -ne 0 ]]; then
        echo "guest exited rc=$guest_rc" >&2
        # If summary already counted failed test groups, do not double-count;
        # only count an extra failure for abnormal termination with failed=0.
        if [[ -z $summary ]] || echo "$summary" | grep -q 'failed=0$'; then
            failed=$((failed + 1))
        fi
    fi
else
    echo "FAIL cgextra_guest binary missing"
    failed=$((failed + 1))
fi

if [[ -f $work/run/out.pdf ]]; then
    if timeout 10 python3 "$here/fixtures_and_checks.py" pdf "$work/run/out.pdf" "$log_dir" </dev/null; then
        passed=$((passed + 1))
    else
        echo "FAIL cgextra_pdf_pages_pixels"
        failed=$((failed + 1))
    fi
else
    echo "FAIL cgextra_pdf file not generated by guest"
    failed=$((failed + 1))
fi

if [[ -f $work/guest.out ]]; then
    if timeout 10 python3 "$here/fixtures_and_checks.py" diffs "$work/guest.out" "$log_dir" </dev/null; then
        passed=$((passed + 1))
    else
        echo "FAIL cgextra_diff_images"
        failed=$((failed + 1))
    fi
fi

echo "CGEXTRA_RUN_SUMMARY runner=$runner passed=$passed failed=$failed log_dir=$log_dir"
if [[ $failed -gt 0 ]]; then
    exit 1
fi
exit 0
