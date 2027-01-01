#!/usr/bin/env bash
# cf_extra Mach-O guest verification. Usage: run.sh [path-to-macho-run]
set -uo pipefail

here=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$here/../../.." && pwd -P)
runner=${1:-"$root/build/compat/macho-run"}
if [[ ! -x $runner ]]; then
    echo "FAIL cfextra_runner_missing: $runner" >&2
    exit 1
fi
runner=$(cd "$(dirname "$runner")" && pwd -P)/$(basename "$runner")

for tool in clang python3 timeout; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "FAIL cfextra_missing_tool_$tool" >&2
        exit 1
    fi
done

ulimit -c 0
work=$(mktemp -d "${TMPDIR:-/tmp}/cfextra-test-XXXXXXXX")
work=$(realpath "$work")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/home" "$work/tmp"
export HOME="$work/home" TMPDIR="$work/tmp"

passed=0
failed=0
record_pass() { passed=$((passed + 1)); echo "PASS cfextra_$1"; }
record_fail() { failed=$((failed + 1)); echo "FAIL cfextra_$1"; }

cf_lib="/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation"
exports_file="$work/exports.txt"
if timeout 30 "$runner" --exports >"$exports_file" 2>"$work/exports.err"; then
    if python3 - "$exports_file" "$here/bindings.txt" "$cf_lib" <<'PY'
import re, sys
exports_lines = [l.rstrip("\n") for l in open(sys.argv[1]) if l.strip()]
seen = set()
for line in exports_lines:
    parts = line.split("\t")
    if len(parts) != 2:
        raise SystemExit(f"malformed export line: {line!r}")
    key = (parts[0], parts[1])
    if key in seen:
        raise SystemExit(f"duplicate export: {key}")
    seen.add(key)
cf_lib = sys.argv[3]
syms = []
for line in open(sys.argv[2]):
    m = re.match(r'\s*BIND\("([^"]+)",\s*"([^"]+)"', line)
    if m:
        if m.group(1) != cf_lib:
            raise SystemExit(f"unexpected install name {m.group(1)}")
        syms.append(m.group(2))
if len(syms) != 17 or len(set(syms)) != len(syms):
    raise SystemExit(f"expected 17 distinct bindings, got {len(syms)}")
missing = [s for s in syms if (cf_lib, s) not in seen]
if missing:
    raise SystemExit(f"missing cf_extra exports: {missing}")
print(f"exports verified: {len(syms)}/{len(syms)} cf_extra symbols present, no duplicate exports")
PY
    then
        record_pass exports
    else
        record_fail exports
    fi
else
    record_fail exports
fi

tbd="$work/CoreFoundationExtra.tbd"
if python3 "$here/make_tbd.py" "$root/tests/compat/CoreFoundation.tbd" "$here/bindings.txt" "$tbd"; then
    record_pass tbd_merge
else
    record_fail tbd_merge
fi

guest="$work/cfextra_guest"
if clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding \
    -fstack-protector-strong -std=c11 -Wall -Wextra -Werror \
    -I"$root/compat/include" -I"$root/compat" -I"$root/tests/compat/include" \
    "$here/cfextra_guest.c" \
    "$tbd" "$root/tests/compat/libSystem.tbd" \
    -o "$guest" 2>"$work/compile.err"; then
    record_pass guest_compile
else
    cat "$work/compile.err" >&2
    record_fail guest_compile
fi

modes=(
    url_escape
    url_decode
    url_bytes_strict
    charset_basic
    charset_predef
    charset_find
    plist_roundtrip
    plist_mutability
    plist_valid
    plist_negative
    plist_stress
)

for mode in "${modes[@]}"; do
    mdir="$work/run_$mode"
    mkdir -p "$mdir/tmp"
    rc=0
    if [[ -x $guest ]]; then
        (cd "$mdir" && ulimit -c 0 && HOME="$mdir" TMPDIR="$mdir/tmp" \
            timeout 20 "$runner" "$guest" "$mode" </dev/null >stdout.log 2>stderr.log) || rc=$?
    else
        rc=127
    fi
    if [[ $rc -eq 0 ]] && grep -Fq "CASE_OK $mode" "$mdir/stdout.log" 2>/dev/null; then
        record_pass "$mode"
    else
        record_fail "$mode"
        echo "  mode=$mode rc=$rc" >&2
        tail -20 "$mdir/stderr.log" "$mdir/stdout.log" 2>/dev/null | sed 's/^/  /' >&2
    fi
done

echo "CFEXTRA_SUMMARY passed=$passed failed=$failed runner=$runner"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
