#!/usr/bin/env bash
# D10 libSystem / POSIX ABI end-to-end tests on self-built Mach-O guests.
# Usage: bash tests/compat/posix/run.sh [runner-path]
# Default runner is $root/build/compat/macho-run; pass a private runner path
# to validate an isolated module build without touching the default runner.
set -eEuo pipefail

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)

runner=${1:-"$root/build/compat/macho-run"}
if [[ ! -x $runner || ! -f $runner ]]; then
    echo "FAIL posix_runner: runner is not an executable file: $runner" >&2
    exit 2
fi
runner=$(realpath "$runner")

command -v clang >/dev/null
command -v llvm-nm >/dev/null
command -v python3 >/dev/null
command -v timeout >/dev/null

work=$(mktemp -d)
trap 'chmod -R u+rwx -- "$work" 2>/dev/null; rm -rf -- "$work"' EXIT

mkdir -p "$work/gen" "$work/lib" "$work/home" "$work/tmp" "$work/cwd"
passed=0
failed=0

pass_case() {
    echo "PASS posix_$1"
    passed=$((passed + 1))
}

fail_case() {
    local name=$1 why=$2
    echo "FAIL posix_${name}: ${why}" >&2
    failed=$((failed + 1))
}

# 1. Extract SDK-verified Darwin constants (errno, O_*, AT_*, CLOCK_*, etc.).
if python3 "$fx/gen_darwin_header.py" "$root" "$work/gen/darwin_constants.h" clang >"$work/gen.log" 2>&1; then
    pass_case sdk_constants
else
    fail_case sdk_constants "$(cat "$work/gen.log")"
    exit 1
fi

# 2. Compile self-built Mach-O guest using libSystemFull.tbd.
cp "$fx/libSystemFull.tbd" "$work/lib/libSystem.tbd"
if clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fno-builtin \
    -fstack-protector-strong -Wall -Wextra -Werror \
    -I"$fx/include" -I"$work/gen" \
    "$fx/posix_guest.c" -L"$work/lib" -lSystem -o "$work/posix_guest" 2>"$work/build.log"; then
    pass_case guest_build
else
    fail_case guest_build "$(cat "$work/build.log")"
    exit 1
fi

# 3. Verify every undefined symbol of the guest binary is declared in libSystemFull.tbd.
if python3 - "$fx/libSystemFull.tbd" "$work/posix_guest" <<'PY'
import re, subprocess, sys
tbd = open(sys.argv[1]).read()
m = re.search(r"symbols:\s*\[(.*?)\]", tbd, re.S)
assert m, "symbols list missing in tbd"
tbd_syms = {s.strip() for s in m.group(1).split(',') if s.strip()}
out = subprocess.check_output(["llvm-nm", "-u", sys.argv[2]], text=True)
undef = {line.split()[-1] for line in out.splitlines() if line.strip()}
missing = sorted(undef - tbd_syms)
if missing:
    print("symbols missing from libSystemFull.tbd:", ", ".join(missing))
    sys.exit(1)
print(f"all {len(undef)} guest undefined symbols declared in libSystemFull.tbd")
PY
then
    pass_case tbd_symbols
else
    fail_case tbd_symbols "guest imports symbols not in libSystemFull.tbd"
fi

# 4. Execute guest in isolated temp tree with strict limits and clean env.
guest_root="$work/guest tree 中文"
set +e
(
    cd "$work/cwd" || exit 125
    ulimit -c 0
    HOME="$work/home" TMPDIR="$work/tmp" TZ=UTC LC_ALL=C \
        timeout 10 "$runner" "$work/posix_guest" "$guest_root" </dev/null
) >"$work/guest.out" 2>"$work/guest.err"
rc=$?
set -e

expected_names=$(sed -n 's/^        {"\([^"]*\)",.*/\1/p' "$fx/posix_guest.c" | sort)

if [[ $rc -eq 0 ]]; then
    pass_case guest_exit_zero
else
    fail_case guest_exit_zero "rc=$rc stderr=$(head -c 400 "$work/guest.err")"
fi

# Check each expected test reported PASS exactly once, and none reported FAIL.
actual_passes=$(grep -E '^PASS posix_' "$work/guest.out" | sed 's/^PASS posix_//' | sort || true)
if [[ $actual_passes == "$expected_names" && -n $expected_names ]]; then
    pass_case guest_pass_set
    # Emit one PASS posix_<name> per verified guest item.
    while IFS= read -r name; do
        [[ -n $name ]] && pass_case "$name"
    done <<< "$expected_names"
else
    fail_case guest_pass_set "guest PASS set mismatch; stdout=$(grep -E '^(PASS|FAIL|SUMMARY)' "$work/guest.out" | tr '\n' ' ')"
fi

summary_line=$(grep -E '^SUMMARY posix passed=[0-9]+ failed=[0-9]+$' "$work/guest.out" || true)
if [[ $summary_line == "SUMMARY posix passed=$(wc -l <<< "$expected_names" | tr -d ' ') failed=0" ]]; then
    pass_case guest_summary_count
else
    fail_case guest_summary_count "summary='$summary_line'"
fi

# 5. Independent host-side verification of file contents and cleanups.
if python3 - "$guest_root" <<'PY'
import os, sys
g = sys.argv[1]
p = os.path.join(g, "atomic_target.txt")
assert os.path.isfile(p), "atomic target missing"
with open(p, "rb") as f:
    data = f.read()
assert data == b"REPLACED", f"atomic target content wrong: {data!r}"
assert not os.path.exists(os.path.join(g, "atomic_target.txt.tmp")), "temp rename source still exists"
# Files deliberately left from successful tests or cleaned inside tests must be absent.
for gone in ["flags_keep.txt", "umask_test.txt", "stat12345.bin", "link_to_12345",
             "目录 with space", "readonly_dir", "readonly_file.txt"]:
    assert not os.path.exists(os.path.join(g, gone)), f"expected cleanup of {gone}"
PY
then
    pass_case host_file_contents
else
    fail_case host_file_contents "host verification of temp tree failed"
fi

# 6. Negative proof: mprotect is intentionally NOT bound (strong import fails before main).
cat >"$work/neg_extra.tbd" <<'EOF'
--- !tapi-tbd
tbd-version: 4
targets: [ x86_64-macos ]
install-name: '/usr/lib/libSystem.B.dylib'
exports:
  - targets: [ x86_64-macos ]
    symbols: [ _mprotect ]
...
EOF
if clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fno-builtin \
    -I"$fx/include" "$fx/neg_mprotect.c" "$fx/libSystemFull.tbd" "$work/neg_extra.tbd" \
    -o "$work/neg_mprotect" 2>"$work/neg_build.log"; then
    set +e
    (
        cd "$work/cwd" || exit 125
        ulimit -c 0
        HOME="$work/home" TMPDIR="$work/tmp" \
            timeout 10 "$runner" "$work/neg_mprotect" </dev/null
    ) >"$work/neg.out" 2>&1
    nrc=$?
    set -e
    if [[ $nrc -eq 126 ]] && grep -Fq 'macho-run: missing import: /usr/lib/libSystem.B.dylib _mprotect' "$work/neg.out" \
        && ! grep -q 'MAIN_SHOULD_NOT_RUN' "$work/neg.out"; then
        pass_case unbound_mprotect_rejected
    else
        fail_case unbound_mprotect_rejected "rc=$nrc out=$(cat "$work/neg.out")"
    fi
else
    fail_case unbound_mprotect_rejected "negative fixture failed to link: $(cat "$work/neg_build.log")"
fi

echo "posix summary: passed=$passed failed=$failed"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
