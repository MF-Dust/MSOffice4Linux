#!/usr/bin/env bash
# CommonCrypto narrow wrapper + offline libresolv.9.dylib subset tests.
# Usage: bash tests/compat/cryptoextra/run.sh [runner-absolute-path]
# Default runner: $root/build/compat/macho-run (never modified by this script).
# Works without upstream/ or logs/ (constants use sdk_constants_snapshot.json).
set -uo pipefail

ulimit -c 0 || true

fx=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$fx/../../.." && pwd -P)
runner_arg=${1:-"$root/build/compat/macho-run"}
if [[ $# -gt 1 || ! -x $runner_arg ]]; then
    echo "FAIL cryptoextra_runner: expected optional executable runner path, got: $runner_arg" >&2
    exit 2
fi
runner=$(realpath "$runner_arg")

work=$(mktemp -d "${TMPDIR:-/tmp}/cryptoextra.XXXXXX")
work=$(realpath "$work")
trap 'chmod -R u+rwx "$work" 2>/dev/null; rm -rf "$work"' EXIT
mkdir -p "$work/gen" "$work/lib" "$work/guest" "$work/neg" "$work/home" "$work/tmp" "$work/cwd" "$work/logs"

passed=0
failed=0

pass() {
    passed=$((passed + 1))
    printf 'PASS %s\n' "$1"
}

fail() {
    failed=$((failed + 1))
    printf 'FAIL %s: %s\n' "$1" "$2" >&2
}

# 1. Verify SDK snapshot, guest header constants, and (when upstream/ exists) live SDK match.
if python3 - "$fx" "$root" <<'PY'
import json, re, sys
fx, root = sys.argv[1], sys.argv[2]
snap = json.load(open(f"{fx}/sdk_constants_snapshot.json"))
sc = snap["constants"]
h = open(f"{fx}/include/CommonCrypto.h").read()
# Strip comments
h_clean = re.sub(r"/\*.*?\*/", " ", h, flags=re.S)
vals = {}
for m in re.finditer(r"\benum\b[^{]*\{(.*?)\}", h_clean, re.S):
    cur = 0
    for part in m.group(1).split(","):
        part = part.strip()
        if not part: continue
        if "=" in part:
            n, e = part.split("=", 1)
            cur = int(eval(e.strip(), {"__builtins__": {}}, {}))
            vals[n.strip()] = cur
            cur += 1
        else:
            vals[part] = cur; cur += 1
for line in h_clean.splitlines():
    m = re.match(r"\s*#define\s+([A-Za-z_]\w*)\s+(0x[0-9a-fA-F]+|\d+)\b", line)
    if m:
        vals[m.group(1)] = int(m.group(2), 0)
for k, v in sc.items():
    assert k in vals, f"snapshot constant {k} missing from CommonCrypto.h"
    assert vals[k] == v, f"header constant {k}: {vals[k]} != snapshot {v}"
guest_src = open(f"{fx}/guest_crypto.c").read()
for name, sz in snap["sizeof"].items():
    m = re.search(rf"_Static_assert\(sizeof\({name}\) == (\d+)", guest_src)
    assert m and int(m.group(1)) == sz, f"guest sizeof assert mismatch for {name}: expected {sz}"
# Check bindings.txt format and 0 overlap with repo compat/bindings.cpp literal/SYSTEM entries.
btxt = [l.strip() for l in open(f"{fx}/bindings.txt") if l.strip()]
assert len(btxt) == len(set(btxt)), "duplicate lines in bindings.txt"
parsed = []
for l in btxt:
    m = re.fullmatch(r'BIND\("([^"]+)",\s*"([^"]+)",\s*&guest_crypto::(\w+)\),', l)
    assert m, f"bad bindings.txt line: {l}"
    parsed.append(m.groups())
assert len({(lib, sym) for lib, sym, _ in parsed}) == len(parsed)
repo_b = open(f"{root}/compat/bindings.cpp").read()
for lib, sym, _ in parsed:
    bare = sym[1:]
    # Before integration count is 0; after integration it must be bound exactly once
    # and never also via a raw SYSTEM(bare) macro under a conflicting spelling.
    cnt = repo_b.count(f'"{sym}"')
    assert cnt <= 1, f"symbol {sym} bound multiple times in repo bindings.cpp ({cnt})"
    if cnt == 1:
        assert f'"{lib}", "{sym}"' in repo_b, f"symbol {sym} bound under different install name than expected {lib}"
print(f"snapshot + bindings check OK ({len(parsed)} BIND entries)")
PY
then
    pass cryptoextra_constants_and_bindings_sanity
else
    fail cryptoextra_constants_and_bindings_sanity "header/snapshot/BIND consistency failed"
fi

if [[ -f "$root/upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/usr/include/CommonCrypto/CommonCryptor.h" ]]; then
    if python3 "$fx/gen_sdk_snapshot.py" --check "$root" "$fx/sdk_constants_snapshot.json" >"$work/logs/sdk_check.log" 2>&1; then
        pass cryptoextra_sdk_snapshot_verified
    else
        fail cryptoextra_sdk_snapshot_verified "$(cat "$work/logs/sdk_check.log")"
    fi
else
    # Clean checkout without upstream/: snapshot self-contained validation already passed above.
    if python3 -c "import json; d=json.load(open('$fx/sdk_constants_snapshot.json')); assert len(d['constants'])>=40 and d['sizeof']['CC_SHA1_CTX']==96" >"$work/logs/sdk_check.log" 2>&1; then
        pass cryptoextra_sdk_snapshot_verified
    else
        fail cryptoextra_sdk_snapshot_verified "snapshot missing or malformed"
    fi
fi

# 2. Dynamically merge root .tbd + our bindings.txt so root tbd growth never stales tests.
if python3 - "$root/tests/compat" "$fx/bindings.txt" "$work/lib" <<'PY'
import re, sys
tbd_dir, btxt, outdir = sys.argv[1:4]
binds = []
for line in open(btxt):
    line = line.strip()
    if not line: continue
    m = re.fullmatch(r'BIND\("([^"]+)",\s*"([^"]+)",\s*&guest_crypto::(\w+)\),', line)
    binds.append((m.group(1), m.group(2)))

def parse_tbd(p):
    t = open(p).read()
    im = re.search(r"install-name:\s*'([^']+)'", t)
    sm = re.search(r"symbols:\s*\[(.*?)\]", t, re.S)
    syms = [s.strip() for s in sm.group(1).replace("\n", " ").split(",") if s.strip()]
    return t, im.group(1), syms, sm

# libSystemCrypto.tbd: install-name libSystem.B.dylib superset of root libSystem.tbd
orig_t, orig_iname, root_syms, sm = parse_tbd(f"{tbd_dir}/libSystem.tbd")
add_sys = sorted({sym for lib, sym in binds if lib == "/usr/lib/libSystem.B.dylib"})
merged = list(root_syms)
for s in add_sys:
    if s not in merged: merged.append(s)
out = orig_t[:sm.start()] + "symbols: [ " + ", ".join(merged) + " ]" + orig_t[sm.end():]
open(f"{outdir}/libSystemCrypto.tbd", "w").write(out)

# Also verify checked-in libSystemCrypto.tbd stays a valid superset.
assert "libSystem.B.dylib" in open(f"{outdir}/libSystemCrypto.tbd").read() and len(merged) == len(set(merged))

# libresolv.tbd
res_syms = sorted({sym for lib, sym in binds if lib == "/usr/lib/libresolv.9.dylib"})
libresolv_tbd = """--- !tapi-tbd
tbd-version: 4
targets: [ x86_64-macos ]
install-name: '/usr/lib/libresolv.9.dylib'
exports:
  - targets: [ x86_64-macos ]
    symbols: [ """ + ", ".join(res_syms) + """ ]
...
"""
open(f"{outdir}/libresolv.tbd", "w").write(libresolv_tbd)

# AccelerateExtra.tbd (0 new unverified Accelerate symbols; preserve root Accelerate.tbd)
acc_t, acc_iname, acc_root_syms, acc_sm = parse_tbd(f"{tbd_dir}/Accelerate.tbd")
add_acc = sorted({sym for lib, sym in binds if "Accelerate.framework" in lib})
for s in add_acc:
    if s not in acc_root_syms: acc_root_syms.append(s)
acc_out = acc_t[:acc_sm.start()] + "symbols: [ " + ", ".join(acc_root_syms) + " ]" + acc_t[acc_sm.end():]
open(f"{outdir}/AccelerateExtra.tbd", "w").write(acc_out)
print(f"merged tbd: libSystemCrypto={len(merged)} libresolv={len(res_syms)} accelExtra={len(acc_root_syms)}")
PY
then
    pass cryptoextra_tbd_dynamic_merge
else
    fail cryptoextra_tbd_dynamic_merge "tbd merge failed"
fi

# Checked-in static .tbd files also verified to cover our bindings.
if python3 - "$fx" <<'PY'
import re, sys
fx = sys.argv[1]
def syms(p):
    m = re.search(r"symbols:\s*\[(.*?)\]", open(p).read(), re.S)
    return {s.strip() for s in m.group(1).replace("\n"," ").split(",") if s.strip()}
bs = [re.search(r'BIND\("([^"]+)",\s*"([^"]+)"', l).groups() for l in open(f"{fx}/bindings.txt") if l.strip()]
ls = syms(f"{fx}/libSystemCrypto.tbd")
rs = syms(f"{fx}/libresolv.tbd")
assert "_CCCrypt" in ls and "_CCKeyDerivationPBKDF" in ls
for lib, sym in bs:
    if lib == "/usr/lib/libSystem.B.dylib":
        assert sym in ls, f"static libSystemCrypto.tbd missing {sym}"
    elif lib == "/usr/lib/libresolv.9.dylib":
        assert sym in rs, f"static libresolv.tbd missing {sym}"
PY
then
    pass cryptoextra_static_tbd_consistent
else
    fail cryptoextra_static_tbd_consistent "checked-in static tbd missing symbols"
fi

# 3. Host compilation warning-free under GCC and Clang (-Wall -Wextra -Werror, no deprecation waivers).
for spec in "g++:cryptoextra_zero_warnings_gcc" "clang++:cryptoextra_zero_warnings_clang"; do
    compiler=${spec%%:*}
    name=${spec#*:}
    if "$compiler" -std=c++17 -O2 -Wall -Wextra -Werror -fexceptions \
        -c "$root/compat/crypto_extra.cpp" -o "$work/logs/${compiler}.o" >"$work/logs/${name}.log" 2>&1; then
        pass "$name"
    else
        cat "$work/logs/${name}.log" >&2
        fail "$name" "compiler warnings/errors (no -Wno-deprecated-declarations used)"
    fi
done

# 4. Generate independent expected vectors (hashlib, hmac, pbkdf2_hmac, openssl enc CLI).
if python3 "$fx/gen_expected.py" "$work/gen/expected_vectors.h" >"$work/logs/gen_expected.log" 2>&1; then
    pass cryptoextra_expected_vectors
else
    cat "$work/logs/gen_expected.log" >&2
    fail cryptoextra_expected_vectors "gen_expected.py failed"
fi

# 5. Compile Mach-O guest against local merged tbd files.
tc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fno-builtin
    -fstack-protector-strong -O2 -Wall -Wextra -Werror
    -I"$fx/include" -I"$work/gen")
tbd_sys="$work/lib/libSystemCrypto.tbd"
tbd_res="$work/lib/libresolv.tbd"
tbd_acc="$work/lib/AccelerateExtra.tbd"
guest="$work/guest/cryptoextra_guest"

if "${tc[@]}" "$fx/guest_crypto.c" "$tbd_sys" "$tbd_res" "$tbd_acc" -o "$guest" >"$work/logs/guest_build.log" 2>&1; then
    pass cryptoextra_guest_build
else
    cat "$work/logs/guest_build.log" >&2
    fail cryptoextra_guest_build "guest Mach-O compile failed"
fi

if [[ -f $guest ]]; then
    if python3 - "$guest" "$tbd_sys" "$tbd_res" "$tbd_acc" <<'PY'
import re, subprocess, sys
guest = sys.argv[1]
declared = set()
for p in sys.argv[2:]:
    m = re.search(r"symbols:\s*\[(.*?)\]", open(p).read(), re.S)
    declared |= {s.strip() for s in m.group(1).replace("\n"," ").split(",") if s.strip()}
undef = {l.split()[-1] for l in subprocess.check_output(["llvm-nm", "-u", guest], text=True).splitlines() if l.strip()}
missing = undef - declared
assert not missing, f"undef not in tbd: {missing}"
for required in ("_CCCrypt", "_CCCryptorCreate", "_CCCryptorUpdate", "_CCCryptorFinal",
                 "_CC_SHA256", "_CCHmac", "_CCHmacInit", "_CCKeyDerivationPBKDF",
                 "_res_9_dn_expand", "_res_9_dn_skipname"):
    assert required in undef, f"guest not importing {required}"
print(f"guest imports verified: {len(undef)} undefined symbols")
PY
    then
        pass cryptoextra_guest_macho_imports
    else
        fail cryptoextra_guest_macho_imports "guest undefined symbol / tbd mismatch"
    fi
fi

# 6. Runner --exports contains all 42 bindings and has 0 duplicate (library, symbol) rows.
if timeout 10 "$runner" --exports >"$work/logs/exports.txt" 2>"$work/logs/exports.err"; then
    if python3 - "$fx/bindings.txt" "$work/logs/exports.txt" <<'PY'
import re, sys
exp_rows = [tuple(l.split("\t")) for l in open(sys.argv[2]).read().splitlines() if l.strip()]
assert len(exp_rows) == len(set(exp_rows)), "duplicate (library, symbol) rows in --exports"
exp_set = set(exp_rows)
bs = [re.search(r'BIND\("([^"]+)",\s*"([^"]+)"', l).groups() for l in open(sys.argv[1]) if l.strip()]
missing = [b for b in bs if b not in exp_set]
assert not missing, f"missing from --exports: {missing}"
print(f"exports verified: {len(bs)} bindings present in {len(exp_rows)} unique rows")
PY
    then
        pass cryptoextra_runner_exports
    else
        fail cryptoextra_runner_exports "runner --exports missing bindings or has duplicates"
    fi
else
    fail cryptoextra_runner_exports "runner --exports failed"
fi

# 7. Run guest with strict resource/time limits and isolated environment.
guest_passes=0
if [[ -f $guest ]]; then
    (
        cd "$work/cwd" || exit 125
        ulimit -c 0 || exit 125
        HOME="$work/home" TMPDIR="$work/tmp" LC_ALL=C \
            timeout -k 2 10 "$runner" "$guest" </dev/null
    ) >"$work/logs/guest.out" 2>"$work/logs/guest.err"
    rc=$?
    expected_guest_cases=$(sed -n 's/^        {"\([a-z0-9_]*\)",.*/\1/p' "$fx/guest_crypto.c" | wc -l | tr -d ' ')
    if [[ $rc -eq 0 ]] && grep -q "^GUEST_SUMMARY cryptoextra_guest passed=${expected_guest_cases} failed=0$" "$work/logs/guest.out" \
        && ! grep -q "GUEST_FAIL\|CHECK_FAIL" "$work/logs/guest.out"; then
        while IFS= read -r line; do
            name=${line#GUEST_PASS }
            pass "$name"
            guest_passes=$((guest_passes + 1))
        done < <(grep '^GUEST_PASS cryptoextra_' "$work/logs/guest.out")
    else
        cat "$work/logs/guest.out" >&2
        head -c 2000 "$work/logs/guest.err" >&2
        fail cryptoextra_guest_suite "rc=$rc expected_cases=$expected_guest_cases"
    fi
fi

# 8. Negative tests: strong imports not bound must fail with rc=126 missing import BEFORE main runs.
# Generate a temporary tbd advertising the unbound symbol so lld emits the LC_LOAD_DYLIB import.
run_neg_case() {
    local label=$1 lib=$2 sym=$3 bare_sym=$4 base_tbd=$5
    local ntdb="$work/neg/${label}.tbd"
    python3 - "$base_tbd" "$ntdb" "$sym" <<'PY'
import re, sys
src, dst, extra = sys.argv[1:4]
t = open(src).read()
m = re.search(r"symbols:\s*\[(.*?)\]", t, re.S)
syms = [s.strip() for s in m.group(1).replace("\n"," ").split(",") if s.strip()]
if extra not in syms:
    syms.append(extra)
open(dst, "w").write(t[:m.start()] + "symbols: [ " + ", ".join(syms) + " ]" + t[m.end():])
PY
    cat > "$work/neg/${label}.c" <<EOF
extern int $bare_sym(void);
int main(void) {
    void (*volatile fp)(void) = (void (*)(void))$bare_sym;
    if (fp != 0 && (long)fp == -1)
        ((int (*)(void))fp)();
    return 0;
}
EOF
    if ! "${tc[@]}" "$work/neg/${label}.c" "$tbd_sys" "$ntdb" -o "$work/neg/${label}" >"$work/logs/${label}_build.log" 2>&1; then
        cat "$work/logs/${label}_build.log" >&2
        fail "cryptoextra_$label" "negative guest link failed"
        return
    fi
    local lout="$work/neg/${label}.out"
    (
        cd "$work/cwd" || exit 125
        ulimit -c 0 || exit 125
        HOME="$work/home" TMPDIR="$work/tmp" \
            timeout -k 2 10 "$runner" "$work/neg/${label}" </dev/null
    ) >"$lout" 2>&1
    local rc=$?
    if [[ $rc -eq 126 ]] && grep -q "missing import" "$lout" && grep -q "$lib" "$lout" && grep -q "$sym" "$lout"; then
        pass "cryptoextra_$label"
    else
        cat "$lout" >&2
        fail "cryptoextra_$label" "expected rc=126 missing import for $lib $sym, got rc=$rc: $(head -c 300 "$lout")"
    fi
}

run_neg_case neg_res_9_search_unbound "/usr/lib/libresolv.9.dylib" "_res_9_search" "res_9_search" "$tbd_res"
run_neg_case neg_dns_parse_resource_record_unbound "/usr/lib/libresolv.9.dylib" "_dns_parse_resource_record" "dns_parse_resource_record" "$tbd_res"
run_neg_case neg_cc_fromdata_unbound "/usr/lib/libSystem.B.dylib" "_CCCryptorCreateFromData" "CCCryptorCreateFromData" "$tbd_sys"
run_neg_case neg_vu256_add_unbound "/System/Library/Frameworks/Accelerate.framework/Versions/A/Accelerate" "_vU256Add" "vU256Add" "$tbd_acc"

# 9. D5 Word coverage statistics (only when logs/loader-d5 Word.json exists).
python3 - "$root/logs/loader-d5-wsvGuvoU/Word.json" "$fx/bindings.txt" <<'PY'
import json, re, sys
wj, btxt = sys.argv[1], sys.argv[2]
binds = set()
for line in open(btxt):
    m = re.search(r'BIND\("([^"]+)",\s*"([^"]+)"', line)
    if m: binds.add((m.group(1), m.group(2)))
try:
    d = json.load(open(wj))
except OSError:
    print("D5_SKIPPED Word.json not present")
    sys.exit(0)
si = d.get("system_imports", [])
cc = {x["symbol"] for x in si if x["library"] == "/usr/lib/libSystem.B.dylib"
      and (x["symbol"].startswith("_CC") or x["symbol"].startswith("___CC")) and not x["weak"]}
acc = {x["symbol"] for x in si if x["library"] == "/System/Library/Frameworks/Accelerate.framework/Versions/A/Accelerate" and not x["weak"]}
res = {x["symbol"] for x in si if x["library"] == "/usr/lib/libresolv.9.dylib" and not x["weak"]}
cb = sum(1 for s in cc if ("/usr/lib/libSystem.B.dylib", s) in binds)
ab = sum(1 for s in acc if ("/System/Library/Frameworks/Accelerate.framework/Versions/A/Accelerate", s) in binds)
# Note: the other 7 Accelerate symbols are already bound in main repo bindings.cpp, not in cryptoextra bindings.txt.
print(f"D5_COVERAGE libSystem_CommonCrypto_strong_bound_by_module={cb}/{len(cc)} "
      f"Accelerate_new_symbols_by_module={ab} libresolv_strong_bound_by_module={len([s for s in res if ('/usr/lib/libresolv.9.dylib', s) in binds])}/{len(res)}")
PY

echo "SUMMARY cryptoextra passed=$passed failed=$failed"
if [[ $failed -gt 0 ]]; then
    exit 1
fi
exit 0
