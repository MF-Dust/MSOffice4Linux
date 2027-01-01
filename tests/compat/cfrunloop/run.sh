#!/usr/bin/env bash
# D16/D17 CFRunLoop + local CFNotificationCenter guest test suite.
# Usage: bash tests/compat/cfrunloop/run.sh [/absolute/path/to/macho-run]
# Default runner: <repo>/build/compat/macho-run (never rebuilt or modified by this script).
set -uo pipefail

root=$(cd "$(dirname "$0")/../../.." && pwd -P)
runner=${1:-"$root/build/compat/macho-run"}
if [[ "$runner" != /* ]]; then runner="$root/$runner"; fi
if [[ ! -x "$runner" ]]; then
    echo "FAIL cfrunloop_runner_missing: $runner" >&2
    exit 1
fi
runner=$(cd "$(dirname "$runner")" && pwd -P)/$(basename "$runner")

for tool in clang llvm-nm timeout python3; do
    command -v "$tool" >/dev/null || { echo "FAIL cfrunloop_missing_tool: $tool" >&2; exit 1; }
done

ulimit -c 0
work=$(mktemp -d "${TMPDIR:-/tmp}/cfrunloop-test-XXXXXXXX")
trap 'rm -rf "$work"' EXIT

here="$root/tests/compat/cfrunloop"
cf_lib="/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation"

# Synthesize CoreFoundationExtra.tbd in $work: root CoreFoundation.tbd symbols + our new symbols, deduped.
python3 - "$root/tests/compat/CoreFoundation.tbd" "$here/bindings.txt" "$work/CoreFoundationExtra.tbd" <<'PY'
import re, sys
base_tbd, bind_txt, out_tbd = sys.argv[1:4]
txt = open(base_tbd).read()
base_syms = re.findall(r'(?<![A-Za-z0-9_])_[A-Za-z0-9_]+', txt)
# Filter out any accidental non-symbol matches: keep tokens known in symbols list only.
sym_part = txt[txt.index('symbols:'):]
base_syms = sorted(set(re.findall(r'(?<![A-Za-z0-9_])_[A-Za-z0-9_]+', sym_part)))
binds = open(bind_txt).read()
our_syms = re.findall(r'BIND\("[^"]+",\s*"(_[^"]+)"', binds)
merged = sorted(set(base_syms) | set(our_syms))
tbd = """--- !tapi-tbd
tbd-version: 4
targets: [ x86_64-macos ]
install-name: '/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation'
exports:
  - targets: [ x86_64-macos ]
    symbols: [ %s ]
...
""" % ", ".join(merged)
open(out_tbd, 'w').write(tbd)
print(f"TBD synthesized base={len(base_syms)} added={len(set(our_syms)-set(base_syms))} total={len(merged)}")
PY

cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
    -fblocks -fno-stack-protector -std=c11 -O1 -Wall -Wextra -Werror
    -I"$here/include" -I"$root/compat/include" -I"$here" -I"$root/tests/compat/thread"
    -I"$root/tests/compat/include")

build_guest() {
    local src=$1
    local out=$2
    local log="$work/$(basename "$out").build.log"
    if ! "${cc[@]}" "$here/$src" "$work/CoreFoundationExtra.tbd" "$root/tests/compat/libSystem.tbd" -o "$out" >"$log" 2>&1; then
        echo "FAIL cfrunloop_build_$(basename "$src" .c)"
        cat "$log" >&2
        return 1
    fi
    return 0
}

passed=0
failed=0

# 1. Export audit: all 54 bindings exported under exact install name; zero duplicate lines; forbidden unbound.
if "$runner" --exports > "$work/exports.txt" 2>"$work/exports.err"; then
    if python3 - "$work/exports.txt" "$here/bindings.txt" "$cf_lib" <<'PY'
import re, sys
exports_txt, bind_txt, lib = sys.argv[1:4]
lines = [l.rstrip("\n") for l in open(exports_txt) if l.strip()]
if len(lines) != len(set(lines)):
    dups = [x for x in set(lines) if lines.count(x) > 1]
    print("duplicate export rows:", dups[:10])
    sys.exit(1)
ex = set(tuple(l.split("\t", 1)) for l in lines)
missing = []
for line in open(bind_txt):
    m = re.search(r'BIND\("([^"]+)",\s*"([^"]+)"', line)
    if not m:
        continue
    l, s = m.group(1), m.group(2)
    if l != lib or (l, s) not in ex:
        missing.append((l, s))
forbidden = ["_CFNotificationCenterGetDistributedCenter", "_CFMessagePortCreateLocal"]
bad_forbidden = [s for l, s in ex if s in forbidden]
print(f"exports rows={len(lines)} missing_bound={len(missing)} forbidden_present={len(bad_forbidden)}")
if missing or bad_forbidden:
    print("missing:", missing[:5])
    sys.exit(1)
PY
    then
        echo "PASS cfrunloop_exports"
        passed=$((passed + 1))
    else
        echo "FAIL cfrunloop_exports"
        failed=$((failed + 1))
    fi
else
    echo "FAIL cfrunloop_exports (runner --exports failed)"
    failed=$((failed + 1))
fi

run_case() {
    local name=$1 src=$2 marker=$3
    local bin="$work/bin_$name"
    if ! build_guest "$src" "$bin"; then
        failed=$((failed + 1))
        return
    fi
    local td="$work/td-$name"
    mkdir -p "$td"
    local out="$work/$name.out"
    local rc=0
    (ulimit -c 0; cd "$td" && HOME="$td" TMPDIR="$td" timeout 10 "$runner" "$bin" </dev/null >"$out" 2>&1) || rc=$?
    if [[ $rc == 0 ]] && grep -Fq "$marker" "$out"; then
        echo "PASS cfrunloop_$name"
        passed=$((passed + 1))
    else
        echo "FAIL cfrunloop_$name rc=$rc"
        sed -n '1,30p' "$out" >&2
        failed=$((failed + 1))
    fi
}

run_case timer_basic t_timer_basic.c TIMER_BASIC_OK
run_case timer_repeat t_timer_repeat.c TIMER_REPEAT_OK
run_case source_local t_source_local.c SOURCE_LOCAL_OK
run_case source_cross t_source_cross.c SOURCE_CROSS_OK
run_case blocks_perf t_blocks.c BLOCKS_PERF_OK
run_case notify_local t_notify.c NOTIFY_LOCAL_OK
run_case observer_loop t_observer.c OBSERVER_LOOP_OK

# D5 Word static strong-import coverage for CFRunLoop* / CFNotificationCenter* (read-only metadata).
python3 - "$root/logs/loader-d5-wsvGuvoU/Word.json" "$here/bindings.txt" "$cf_lib" <<'PY'
import json, os, re, sys
wj, btxt, lib = sys.argv[1:4]
if not os.path.isfile(wj):
    print("D5_CF_STRONG skipped (Word.json not found)")
    sys.exit(0)
d = json.load(open(wj))
strong = sorted({e["symbol"] for e in d.get("system_imports", [])
                 if e["library"] == lib and not e["weak"]
                 and (e["symbol"].startswith("_CFRunLoop") or e["symbol"].startswith("_CFNotificationCenter"))})
bound = set(re.findall(r'BIND\("[^"]+",\s*"(_[^"]+)"', open(btxt).read()))
hits = [s for s in strong if s in bound]
miss = [s for s in strong if s not in bound]
data_strong = [s for s in {e["symbol"] for e in d.get("system_imports", []) if e["library"] == lib and not e["weak"]}
               if s.startswith("_kCFRunLoop")]
print(f"D5_CF_STRONG module_bindings={len(bound)} word_strong_rl_nc={len(strong)} hits={len(hits)} missing={miss} data_strong_hits={sum(1 for s in data_strong if s in bound)}/{len(data_strong)}")
PY

echo "SUMMARY cfrunloop passed=$passed failed=$failed"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
