#!/usr/bin/env bash
# D9.2 TLS end-to-end and negative tests for a macho-run binary.
# Usage: bash tests/compat/tls/run.sh [absolute-runner-path]
# Default runner: $root/build/compat/macho-run (only executed, never modified here).
set -uo pipefail
export PYTHONDONTWRITEBYTECODE=1

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)
sdk=$root/tests/compat
patch_tool=$fx/patch_macho.py

if [[ $# -gt 1 ]]; then
    echo "usage: $0 [absolute-runner-path]" >&2
    exit 2
fi
runner=${1:-$root/build/compat/macho-run}
if [[ ! -x $runner || ! -f $runner ]]; then
    echo "runner is not an executable file: $runner" >&2
    exit 2
fi
runner=$(realpath "$runner")

work=$(mktemp -d "${TMPDIR:-/tmp}/tls-tests.XXXXXX") || exit 2
work=$(realpath "$work")
trap 'rm -rf -- "$work"' EXIT

cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
    -O2 -I"$root/compat/include" -I"$sdk/include" -L"$sdk")

passed=0
failed=0

pass_case() { echo "PASS tls_$1"; passed=$((passed + 1)); }
fail_case() { echo "FAIL tls_$1: $2" >&2; failed=$((failed + 1)); }

# Isolated cwd/HOME/TMPDIR and core dumps disabled for every guest process run.
last_rc=0
guest_exec() { # out_file tag cmd...
    local out=$1 tag=$2
    shift 2
    local base=$work/runs/$tag
    mkdir -p "$base/cwd" "$base/home" "$base/tmp"
    last_rc=0
    ( ulimit -c 0
      cd "$base/cwd" || exit 99
      HOME="$base/home" TMPDIR="$base/tmp" timeout 10 "$runner" "$@" </dev/null >"$out" 2>&1
    ) || last_rc=$?
}

# Build shared dylibs used by positive fixtures.
fxdir=$work/fixtures
mkdir -p "$fxdir"
if ! "${cc[@]}" -dynamiclib -Wl,-install_name,@rpath/libtls_a.dylib \
        "$fx/fixture_a.c" "$sdk/libSystem.tbd" -o "$fxdir/libtls_a.dylib" 2>"$work/build.log"; then
    cat "$work/build.log" >&2
    echo "failed to build libtls_a.dylib" >&2
    exit 2
fi
if ! "${cc[@]}" -dynamiclib -Wl,-install_name,@rpath/libtls_b.dylib \
        "$fx/fixture_b.c" "$fxdir/libtls_a.dylib" "$sdk/libSystem.tbd" -o "$fxdir/libtls_b.dylib" 2>>"$work/build.log"; then
    cat "$work/build.log" >&2
    echo "failed to build libtls_b.dylib" >&2
    exit 2
fi

# --- Positive 1: single main executable with local TLS only ---
if "${cc[@]}" "$fx/fixture_single_main.c" "$sdk/libSystem.tbd" -o "$fxdir/single_main" 2>>"$work/build.log"; then
    guest_exec "$work/single.out" single_main "$fxdir/single_main"
    if [[ $last_rc -eq 0 ]] && [[ $(cat "$work/single.out") == "TLS_SINGLE_OK" ]]; then
        pass_case single_main
    else
        fail_case single_main "rc=$last_rc out=$(tr '\n' ' ' < "$work/single.out")"
    fi
else
    fail_case single_main "fixture compile failed"
fi

# --- Positive 2: two dylibs with TLS referencing each other's exported __thread + main ---
if "${cc[@]}" "$fx/fixture_main.c" "$fxdir/libtls_a.dylib" "$fxdir/libtls_b.dylib" \
        "$sdk/libSystem.tbd" -Wl,-rpath,@loader_path -o "$fxdir/two_dylib_main" 2>>"$work/build.log"; then
    guest_exec "$work/two.out" two_dylib "$fxdir/two_dylib_main"
    local_section_types=$(python3 -c '
import sys
sys.path.insert(0, sys.argv[1])
from patch_macho import MachO
m = MachO(sys.argv[2])
print(" ".join(str(x["type"]) for x in m.sections))
' "$fx" "$fxdir/libtls_a.dylib")
    a_info=$(python3 "$patch_tool" inspect "$fxdir/libtls_a.dylib")
    b_info=$(python3 "$patch_tool" inspect "$fxdir/libtls_b.dylib")
    if [[ $last_rc -eq 0 ]] && [[ $(cat "$work/two.out") == "TLS_MAIN_E2E_OK" ]] &&
       [[ $a_info == *"has_tlv_flag=1"* ]] && [[ $b_info == *"has_tlv_flag=1"* ]] &&
       [[ " $local_section_types " == *" 17 "* ]] && [[ " $local_section_types " == *" 18 "* ]] &&
       [[ $b_info != *"descriptors=0"* ]]; then
        pass_case two_dylibs_cross_rw
    else
        fail_case two_dylibs_cross_rw "rc=$last_rc out=$(tr '\n' ' ' < "$work/two.out") a=$a_info b=$b_info"
    fi
else
    fail_case two_dylibs_cross_rw "fixture compile failed"
fi

# --- Positive 3: pure-import TLS dylib with MH_HAS_TLV_DESCRIPTORS set and no own template/descriptors ---
puredir=$fxdir/pure
mkdir -p "$puredir"
if "${cc[@]}" -dynamiclib -Wl,-install_name,@rpath/libtls_pure.dylib \
        "$fx/fixture_pure_import.c" "$fxdir/libtls_a.dylib" "$sdk/libSystem.tbd" \
        -o "$puredir/libtls_pure_raw.dylib" 2>>"$work/build.log" &&
   python3 "$patch_tool" header_flags_or "$puredir/libtls_pure_raw.dylib" "$puredir/libtls_pure.dylib" 0x800000 &&
   cp "$fxdir/libtls_a.dylib" "$puredir/libtls_a.dylib" &&
   "${cc[@]}" "$fx/fixture_pure_import_main.c" "$puredir/libtls_pure.dylib" "$fxdir/libtls_a.dylib" \
        "$sdk/libSystem.tbd" -Wl,-rpath,@loader_path -o "$puredir/pure_main" 2>>"$work/build.log"; then
    p_info=$(python3 "$patch_tool" inspect "$puredir/libtls_pure.dylib")
    guest_exec "$work/pure.out" pure_import "$puredir/pure_main"
    pure_types=$(python3 -c '
import sys; sys.path.insert(0, sys.argv[1])
from patch_macho import MachO
m = MachO(sys.argv[2])
print(" ".join(sorted(set(hex(s["type"]) for s in m.sections if 0x11 <= s["type"] <= 0x15))))
' "$fx" "$puredir/libtls_pure.dylib")
    if [[ $last_rc -eq 0 ]] && [[ $(cat "$work/pure.out") == "TLS_PURE_IMPORT_OK" ]] &&
       [[ $p_info == *"has_tlv_flag=1"* ]] && [[ $p_info == *"descriptors=0"* ]] &&
       [[ $pure_types != *"0x11"* && $pure_types != *"0x12"* && $pure_types != *"0x13"* ]]; then
        pass_case pure_import_tls_flag_dylib
    else
        fail_case pure_import_tls_flag_dylib "rc=$last_rc out=$(tr '\n' ' ' < "$work/pure.out") info=$p_info types=$pure_types"
    fi
else
    fail_case pure_import_tls_flag_dylib "fixture compile or flag patch failed"
fi

# --- Positive 4: register preservation across desc->thunk calls (local + cross-dylib descriptors) ---
if "${cc[@]}" "$fx/fixture_regs.c" "$fxdir/libtls_a.dylib" "$sdk/libSystem.tbd" \
        -Wl,-rpath,@loader_path -o "$fxdir/reg_main" 2>>"$work/build.log"; then
    guest_exec "$work/reg.out" reg_check "$fxdir/reg_main"
    if [[ $last_rc -eq 0 ]] && [[ $(cat "$work/reg.out") == "TLS_REG_OK" ]]; then
        pass_case register_preservation
    else
        fail_case register_preservation "rc=$last_rc out=$(tr '\n' ' ' < "$work/reg.out")"
    fi
else
    fail_case register_preservation "fixture compile failed"
fi

# --- Negative base image (TLS + ctor and main side-effect markers) ---
negdir=$work/neg
mkdir -p "$negdir"
cp "$fxdir/libtls_a.dylib" "$negdir/libtls_a.dylib"
neg_base=$negdir/base_neg
if ! "${cc[@]}" "$fx/fixture_neg_base.c" "$fxdir/libtls_a.dylib" "$sdk/libSystem.tbd" \
        -Wl,-rpath,@loader_path -o "$neg_base" 2>>"$work/build.log"; then
    echo "failed to build negative base fixture" >&2
    exit 2
fi

# expect_tls_reject <name> <exe> [expected_substr]
expect_tls_reject() {
    local name=$1 exe=$2 want=${3:-}
    local out=$work/${name}.out
    guest_exec "$out" "$name" "$exe"
    if [[ $last_rc -ne 126 ]]; then
        fail_case "$name" "rc=$last_rc expected 126; out=$(tr '\n' ' ' < "$out")"
        return
    fi
    if python3 - "$out" "$want" <<'EOF'
import sys
data = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
want = sys.argv[2]
lines = data.splitlines()
ok = (len(lines) == 1 and lines[0].startswith("macho-run: ") and len(lines[0]) > len("macho-run: ") + 2
      and "\r" not in data
      and "TLS_NEG_SIDE_EFFECT" not in data
      and "TLS_ATEXIT" not in data and "TLS_TLV_ATEXIT" not in data)
if want and want not in data:
    ok = False
if not ok:
    print("bad diagnostic output: %r" % data, file=sys.stderr)
sys.exit(0 if ok else 1)
EOF
    then
        pass_case "$name"
    else
        fail_case "$name" "bad output shape: $(tr '\n' ' ' < "$out")"
    fi
}

python3 "$patch_tool" desc_offset "$neg_base" "$negdir/offset_huge" 0xfffffffffffffff8
expect_tls_reject neg_desc_offset_huge "$negdir/offset_huge" "TLS descriptor offset outside template"

python3 "$patch_tool" desc_offset_to_template_size "$neg_base" "$negdir/offset_eq_size"
expect_tls_reject neg_desc_offset_eq_template_size "$negdir/offset_eq_size" "TLS descriptor offset outside template"

python3 "$patch_tool" desc_size_add "$neg_base" "$negdir/size_bad" 1
expect_tls_reject neg_desc_size_not_24 "$negdir/size_bad"

python3 "$patch_tool" desc_size_zero "$neg_base" "$negdir/size_zero"
expect_tls_reject neg_desc_size_zero "$negdir/size_zero"

python3 "$patch_tool" vars_addr_add "$neg_base" "$negdir/vars_addr_unaligned" 2
expect_tls_reject neg_vars_addr_unaligned "$negdir/vars_addr_unaligned"

python3 "$patch_tool" data_align "$neg_base" "$negdir/data_align20" 20
expect_tls_reject neg_data_align_exp20 "$negdir/data_align20"

python3 "$patch_tool" data_addr_add "$neg_base" "$negdir/data_unaligned" 2
expect_tls_reject neg_data_addr_misaligned "$negdir/data_unaligned"

python3 "$patch_tool" vars_initprot "$neg_base" "$negdir/vars_ro" 1
expect_tls_reject neg_vars_initprot_readonly "$negdir/vars_ro"

python3 "$patch_tool" section_11_type_to "$neg_base" "$negdir/sec_0x15" 0x15
expect_tls_reject neg_thread_local_init_0x15 "$negdir/sec_0x15" "thread-local initializer callbacks are unsupported"

# --- Thread-local destructor imports after D11 integration ---
# D9.2 originally expected ___cxa_thread_atexit / __tlv_atexit to be unbound because
# thread-local destructors belonged to D11. D11 now implements and binds them with
# real per-thread LIFO destructor execution (tested end-to-end on guest pthread
# worker threads in tests/compat/thread/run.sh). Update these expectations per
# plan section 10.1, and keep a strong-missing-import rejection negative case for
# a symbol that remains unimplemented.
if "${cc[@]}" "$fx/fixture_atexit_cxa_neg.c" "$sdk/libSystem.tbd" -o "$work/tls_atexit_cxa_ok" 2>>"$work/build.log"; then
    guest_exec "$work/cxa_ok.out" cxa_tls_atexit "$work/tls_atexit_cxa_ok"
    if [[ $last_rc -eq 0 ]] && grep -Fq 'TLS_ATEXIT_CTOR_OR_MAIN_RAN' "$work/cxa_ok.out"; then
        pass_case thread_atexit_cxa_import_executes
    else
        fail_case thread_atexit_cxa_import_executes "rc=$last_rc out=$(cat "$work/cxa_ok.out")"
    fi
else
    fail_case thread_atexit_cxa_import_executes "fixture compile failed"
fi

if "${cc[@]}" "$fx/fixture_atexit_tlv_neg.c" "$sdk/libSystem.tbd" -o "$work/tls_atexit_tlv_ok" 2>>"$work/build.log"; then
    guest_exec "$work/tlv_ok.out" tlv_tls_atexit "$work/tls_atexit_tlv_ok"
    if [[ $last_rc -eq 0 ]] && grep -Fq 'TLS_TLV_ATEXIT_MAIN_RAN' "$work/tlv_ok.out"; then
        pass_case thread_atexit_tlv_import_executes
    else
        fail_case thread_atexit_tlv_import_executes "rc=$last_rc out=$(cat "$work/tlv_ok.out")"
    fi
else
    fail_case thread_atexit_tlv_import_executes "fixture compile failed"
fi

guest_exec "$work/exports.out" exports_check --exports
if [[ $last_rc -eq 0 ]] && python3 - "$work/exports.out" <<'PYEOF'
import sys
need = {"___cxa_thread_atexit", "__tlv_atexit"}
seen = set()
for line in open(sys.argv[1]):
    cols = line.rstrip("\n").split("\t")
    for c in cols:
        if c in need:
            seen.add(c)
sys.exit(0 if seen == need else 1)
PYEOF
then
    pass_case exports_thread_atexit_bound
else
    fail_case exports_thread_atexit_bound "thread destructor symbols missing from --exports"
fi

# Still-unimplemented libSystem strong import must reject before any ctor/main output.
neg_tbd=$work/libSystem_tls_unsupported_sym_neg.tbd
python3 - "$sdk/libSystem.tbd" "$neg_tbd" <<'PYEOF'
import sys
src = open(sys.argv[1]).read()
needle = "symbols: [ "
assert needle in src, "unexpected tbd format"
src = src.replace(needle, "symbols: [ _tls_dtor_impl_not_bound_test, ", 1)
open(sys.argv[2], "w").write(src)
PYEOF
cat > "$work/unbound_tls_sym.c" <<'CEOF'
extern void tls_dtor_impl_not_bound_test(void);
__attribute__((constructor)) static void c(void) { extern int puts(const char *); puts("TLS_NEG_SIDE_EFFECT"); }
int main(void) { tls_dtor_impl_not_bound_test(); return 0; }
CEOF
if "${cc[@]}" "$work/unbound_tls_sym.c" "$neg_tbd" -o "$work/neg_unbound_sym" 2>>"$work/build.log"; then
    expect_tls_reject neg_tls_unbound_strong_import "$work/neg_unbound_sym" "missing import"
else
    fail_case neg_tls_unbound_strong_import "negative fixture compile failed"
fi

echo "tls summary: passed=$passed failed=$failed"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
