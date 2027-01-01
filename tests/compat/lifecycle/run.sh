#!/usr/bin/env bash
# Black-box guest + host tests for D9.1 terminators and D9.3 C/C++ destructors.
# Usage: bash tests/compat/lifecycle/run.sh [macho-run-path]
# Default runner is $root/build/compat/macho-run. Prints PASS lifecycle_<name>
# per passing check and exits non-zero unless failed==0.
set -uo pipefail
ulimit -c 0

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)
sdk=$root/tests/compat

if [[ $# -gt 1 ]]; then
    echo "usage: $0 [macho-run-path]" >&2
    exit 2
fi
runner=${1:-$root/build/compat/macho-run}
if [[ ! -x $runner || ! -f $runner ]]; then
    echo "runner is not an executable file: $runner" >&2
    exit 2
fi
runner=$(realpath "$runner")

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
    -fstack-protector-strong -I"$sdk/include" -L"$sdk")

must() {
    if ! "$@"; then
        echo "FAIL lifecycle_build: command failed: $*" >&2
        exit 1
    fi
}

mkdylib() { # src out install_name extra...
    local src=$1 out=$2 id=$3
    shift 3
    must "${cc[@]}" -dynamiclib -Wl,-install_name,"$id" "$src" "$@" "$sdk/libSystem.tbd" -o "$out"
}

mkexe() { # out src-or-flags...
    local out=$1
    shift
    must "${cc[@]}" "$@" "$sdk/libSystem.tbd" -o "$out"
}

passed=0
failed=0
last_rc=0

guest() { # out exe [args...] -- fresh mktemp cwd/HOME/TMPDIR per guest process
    local out=$1 exe=$2
    shift 2
    local rundir
    rundir=$(mktemp -d "$work/rundir.XXXXXXXX") || exit 1
    mkdir -p "$rundir/home" "$rundir/tmp"
    last_rc=0
    ( cd "$rundir" && ulimit -c 0 && HOME="$rundir/home" TMPDIR="$rundir/tmp" \
        exec timeout 10 "$runner" "$exe" "$@" ) </dev/null >"$out" 2>&1 || last_rc=$?
}

short_diag() {
    local line=''
    IFS= read -r line < "$1" || true
    printf '%.240s' "$line"
}

check_exact() { # name expected-rc expected-bytes
    local name=$1 rc=$2 expected=$3
    local out="$work/$name.out"
    if [[ $last_rc -eq $rc ]] && printf '%s' "$expected" | cmp -s - "$out"; then
        echo "PASS lifecycle_$name"
        passed=$((passed + 1))
    else
        echo "FAIL lifecycle_$name: rc=$last_rc expected_rc=$rc diag=$(short_diag "$out")" >&2
        python3 -c 'import sys; print("actual bytes:", repr(open(sys.argv[1], "rb").read()))' "$out" >&2 || true
        failed=$((failed + 1))
    fi
}

expect_ok() { # name exact-text exe [args...]
    local name=$1 expected=$2 exe=$3
    shift 3
    guest "$work/$name.out" "$exe" "$@"
    check_exact "$name" 0 "$expected"
}

expect_reject() { # name exe phrase
    local name=$1 exe=$2 phrase=$3
    local out="$work/$name.out"
    guest "$out" "$exe"
    if [[ $last_rc -eq 126 && $(wc -l < "$out") -eq 1 ]] &&
       head -n 1 "$out" | grep -Fq 'macho-run: ' &&
       { [[ -z $phrase ]] || grep -Fq "$phrase" "$out"; } &&
       ! grep -Eq 'CTOR_RAN|MAIN_RAN|NT1|NT2|TERM_RAN|DATA_CTOR|EXT_CTOR|TR[12]' "$out"; then
        echo "PASS lifecycle_$name"
        passed=$((passed + 1))
    else
        echo "FAIL lifecycle_$name: rc=$last_rc expected_rc=126 diag=$(short_diag "$out")" >&2
        failed=$((failed + 1))
    fi
}

check_term_sections() { # name binary min-count
    local name=$1 bin=$2 min_count=$3
    local count
    count=$(python3 "$fx/macho_tool.py" term-count "$bin") || count=0
    if llvm-readobj --sections "$bin" 2>/dev/null | grep -Fq 'Type: ModTermFuncPointers (0xA)' &&
       [[ $count -ge $min_count ]]; then
        echo "PASS lifecycle_$name (S_MOD_TERM_FUNC_POINTERS sections=$count)"
        passed=$((passed + 1))
    else
        echo "FAIL lifecycle_$name: term section count=$count expected >= $min_count" >&2
        failed=$((failed + 1))
    fi
}

# ---------------------------------------------------------------------------
# D9.1 fixtures and positive cases
# ---------------------------------------------------------------------------
must mkdir -p "$work/chain" "$work/diamond" "$work/cycle" "$work/noterm" "$work/multi" "$work/d93" "$work/neg"

mkexe "$work/main_terms" "$fx/fixtures/main_terms.c"
mkexe "$work/main_terms37" -DMAIN_RET=37 "$fx/fixtures/main_terms.c"
check_term_sections main_term_section_type "$work/main_terms" 1
expect_ok main_multi_slot_reverse $'MAIN\nT3\nT2\nT1\n' "$work/main_terms"
guest "$work/main_nonzero_return_37.out" "$work/main_terms37"
check_exact main_nonzero_return_37 37 $'MAIN\nT3\nT2\nT1\n'

# Multi-library chain C <- B <- A <- root (reverse completion order).
d=$work/chain
mkdylib "$fx/fixtures/term_lib.c" "$d/libC.dylib" '@loader_path/libC.dylib' -DTAG="'C'"
mkdylib "$fx/fixtures/term_lib.c" "$d/libB.dylib" '@loader_path/libB.dylib' -DTAG="'B'" "$d/libC.dylib"
mkdylib "$fx/fixtures/term_lib.c" "$d/libA.dylib" '@loader_path/libA.dylib' -DTAG="'A'" "$d/libB.dylib"
mkexe "$d/guest" "$fx/fixtures/term_main.c" "$d/libA.dylib"
expect_ok multi_lib_reverse_init $'IC\nIB\nIA\nMAIN\nTR2\nTR1\nTA2\nTA1\nTB2\nTB1\nTC2\nTC1\n' "$d/guest"

# Diamond: shared leaf C initialized once and terminated once.
d=$work/diamond
mkdylib "$fx/fixtures/term_lib.c" "$d/libC.dylib" '@loader_path/libC.dylib' -DTAG="'C'"
mkdylib "$fx/fixtures/term_lib.c" "$d/libA.dylib" '@loader_path/libA.dylib' -DTAG="'A'" "$d/libC.dylib"
mkdylib "$fx/fixtures/term_lib.c" "$d/libB.dylib" '@loader_path/libB.dylib' -DTAG="'B'" "$d/libC.dylib"
mkexe "$d/guest" "$fx/fixtures/term_main.c" "$d/libA.dylib" "$d/libB.dylib"
expect_ok diamond_shared_leaf $'IC\nIA\nIB\nMAIN\nTR2\nTR1\nTB2\nTB1\nTA2\nTA1\nTC2\nTC1\n' "$d/guest"

# Cycle A <-> B with terminators: init by D8 SCC order, term by reverse completion.
d=$work/cycle
mkdylib "$fx/fixtures/term_lib.c" "$d/libB.dylib" '@loader_path/libB.dylib' -DTAG="'B'"
mkdylib "$fx/fixtures/term_lib.c" "$d/libA.dylib" '@loader_path/libA.dylib' -DTAG="'A'" "$d/libB.dylib"
mkdylib "$fx/fixtures/term_lib.c" "$d/libB.dylib" '@loader_path/libB.dylib' -DTAG="'B'" \
    -Xlinker -needed_library -Xlinker "$d/libA.dylib"
mkexe "$d/guest" "$fx/fixtures/term_main.c" "$d/libA.dylib"
if llvm-objdump --macho --dylibs-used "$d/libB.dylib" 2>/dev/null | grep -Fq '@loader_path/libA.dylib'; then
    echo "PASS lifecycle_cycle_back_edge_present"
    passed=$((passed + 1))
else
    echo "FAIL lifecycle_cycle_back_edge_present" >&2
    failed=$((failed + 1))
fi
expect_ok cycle_terminators $'IB\nIA\nMAIN\nTR2\nTR1\nTA2\nTA1\nTB2\nTB1\n' "$d/guest"

# Image without any __mod_term_func section (loader passes empty vector).
d=$work/noterm
mkdylib "$fx/fixtures/term_lib.c" "$d/libP.dylib" '@loader_path/libP.dylib' -DTAG="'P'" -DNO_TERM=1
mkdylib "$fx/fixtures/term_lib.c" "$d/libQ.dylib" '@loader_path/libQ.dylib' -DTAG="'Q'" "$d/libP.dylib"
mkexe "$d/guest" "$fx/fixtures/term_main.c" "$d/libQ.dylib"
expect_ok image_without_term_table $'IP\nIQ\nMAIN\nTR2\nTR1\nTQ2\nTQ1\n' "$d/guest"

# Real zero-size S_MOD_TERM_FUNC_POINTERS section (explicit empty table entry).
mkdir -p "$work/emptytab"
must clang -target x86_64-apple-macos10.15 -c "$fx/fixtures/empty_term.s" -o "$work/emptytab/empty.o"
mkexe "$work/emptytab/raw" "$fx/fixtures/term_main.c" "$work/emptytab/empty.o" "$work/chain/libA.dylib"
must python3 "$fx/macho_tool.py" patch make-term-type "$work/emptytab/raw" "$work/emptytab/guest" __mod_term_func
cp "$work/chain/libA.dylib" "$work/chain/libB.dylib" "$work/chain/libC.dylib" "$work/emptytab/"
# Root has both a normal 2-slot term table and the extra 0-size term table; libC still has its table.
expect_ok empty_term_table $'IC\nIB\nIA\nMAIN\nTR2\nTR1\nTA2\nTA1\nTB2\nTB1\nTC2\nTC1\n' "$work/emptytab/guest"

# Multiple terminator sections in one image (second section type patched to 0xA).
mkexe "$work/multi/raw" "$fx/fixtures/multi_terms.c"
must python3 "$fx/macho_tool.py" patch make-term-type "$work/multi/raw" "$work/multi/guest" __term_extra
check_term_sections multi_two_term_sections "$work/multi/guest" 2
expect_ok multi_term_sections $'MULTI_MAIN\nMB2\nMB1\nMA2\nMA1\n' "$work/multi/guest"

# Interleave of __cxa_atexit, atexit, __attribute__((destructor)) and __mod_term_func.
d=$work/interleave
mkdir -p "$d"
mkdylib "$fx/fixtures/term_lib.c" "$d/libC.dylib" '@loader_path/libC.dylib' -DTAG="'C'" -DREG_CXA=1 -DREG_ATEXIT=1
mkdylib "$fx/fixtures/term_lib.c" "$d/libB.dylib" '@loader_path/libB.dylib' -DTAG="'B'" -DREG_CXA=1 -DREG_ATEXIT=1 "$d/libC.dylib"
mkdylib "$fx/fixtures/term_lib.c" "$d/libA.dylib" '@loader_path/libA.dylib' -DTAG="'A'" -DREG_CXA=1 -DREG_ATEXIT=1 -DWITH_ATTR_DTOR=1 "$d/libB.dylib"
mkexe "$d/g_interleave" "$fx/fixtures/term_main.c" -DROOT_REG=1 -DMAIN_REG=1 -DMAIN_RET=0 "$d/libA.dylib"
mkexe "$d/g_interleave37" "$fx/fixtures/term_main.c" -DROOT_REG=1 -DMAIN_REG=1 -DMAIN_RET=37 "$d/libA.dylib"
mkexe "$d/g_explicit" "$fx/fixtures/term_main.c" -DROOT_REG=1 -DMAIN_EXPLICIT_FINALIZE=1 -DMAIN_REG=1 "$d/libA.dylib"

interleave_body=$'IC\nIB\nIA\nMAIN\nSM\nCM\nSM\nCM\nDA\nSA\nCA\nSB\nCB\nSC\nCC\nTR2\nTR1\nTA2\nTA1\nTB2\nTB1\nTC2\nTC1\n'
expect_ok interleave_cxa_atexit_before_terms "$interleave_body" "$d/g_interleave"
guest "$work/interleave_nonzero37_callbacks_once.out" "$d/g_interleave37"
check_exact interleave_nonzero37_callbacks_once 37 "$interleave_body"

explicit_expected=$'IC\nIB\nIA\nMAIN\nSM\nCM\nDA\nSA\nCA\nSB\nCB\nSC\nCC\nTR2\nTR1\nTA2\nTA1\nTB2\nTB1\nTC2\nTC1\nMAIN_AFTER_FIN\nSM\nCM\n'
expect_ok explicit_finalize_null_static_once "$explicit_expected" "$d/g_explicit"

# ---------------------------------------------------------------------------
# D9.1 negative cases: reject rc=126 before any ctor/main side effect.
# ---------------------------------------------------------------------------
d=$work/neg
mkexe "$d/bad_base" "$fx/fixtures/neg_bad_slot.c"
must python3 "$fx/macho_tool.py" patch zero-slot "$d/bad_base" "$d/neg_zero"
must python3 "$fx/macho_tool.py" patch size-not-multiple "$d/bad_base" "$d/neg_size"
must python3 "$fx/macho_tool.py" patch addr-misaligned "$d/bad_base" "$d/neg_align"
must python3 "$fx/macho_tool.py" patch beyond-file "$d/bad_base" "$d/neg_beyond"
mkdylib "$fx/fixtures/lib_early.c" "$d/libEarlyDep.dylib" '@loader_path/libEarlyDep.dylib'
mkexe "$d/root_bad_raw" "$fx/fixtures/neg_bad_slot.c" "$d/libEarlyDep.dylib"
must python3 "$fx/macho_tool.py" patch zero-slot "$d/root_bad_raw" "$d/root_bad"

expect_reject neg_null_slot "$d/neg_zero" 'invalid terminator target'
expect_reject neg_size_not_multiple "$d/neg_size" 'invalid terminator section'
expect_reject neg_addr_misaligned "$d/neg_align" 'invalid terminator section'
expect_reject neg_section_beyond_file "$d/neg_beyond" ''
expect_reject neg_root_bad_table_blocks_deps "$d/root_bad" 'invalid terminator target'

mkexe "$d/neg_data_root" "$fx/fixtures/neg_data_ptr.c"
mkexe "$d/neg_outside_root" "$fx/fixtures/neg_outside_ptr.c"
expect_reject neg_data_pointer_target "$d/neg_data_root" 'invalid terminator target'
expect_reject neg_outside_image_target "$d/neg_outside_root" 'invalid terminator target'

dpost=$d/post
mkdir -p "$dpost"
mkdylib "$fx/fixtures/lib_early.c" "$dpost/libEarly.dylib" '@loader_path/libEarly.dylib'
mkdylib "$fx/fixtures/neg_bad_slot.c" "$dpost/libBadRaw.dylib" '@loader_path/libBad.dylib' -DBUILD_DYLIB=1
must python3 "$fx/macho_tool.py" patch zero-slot "$dpost/libBadRaw.dylib" "$dpost/libBad.dylib"
mkexe "$dpost/guest" "$fx/fixtures/neg_root_main.c" "$dpost/libEarly.dylib" "$dpost/libBad.dylib"
expect_reject neg_postdep_bad_table_no_ctor_side_effect "$dpost/guest" 'invalid terminator target'

# exit(5) inside a later ctor: completed images' terminators run in reverse completion,
# unfinished image and root terminators never run.
dexit=$work/exitinit
mkdir -p "$dexit"
mkdylib "$fx/fixtures/term_lib.c" "$dexit/libE.dylib" '@loader_path/libE.dylib' -DTAG="'E'"
mkdylib "$fx/fixtures/term_lib.c" "$dexit/libL.dylib" '@loader_path/libL.dylib' -DTAG="'L'" "$dexit/libE.dylib"
mkdylib "$fx/fixtures/exit_in_init.c" "$dexit/libM.dylib" '@loader_path/libM.dylib' "$dexit/libL.dylib"
mkexe "$dexit/guest" "$fx/fixtures/term_main.c" "$dexit/libM.dylib" -Wl,-needed_library,"$dexit/libE.dylib"
guest "$work/exit_during_init_partial_terms.out" "$dexit/guest"
check_exact exit_during_init_partial_terms 5 $'IE\nIL\nEXIT_CTOR\nTL2\nTL1\nTE2\nTE1\n'

# ---------------------------------------------------------------------------
# D9.3 guest tests
# ---------------------------------------------------------------------------
dd=$work/d93
mkdylib "$fx/fixtures/dso_lib.c" "$dd/libDA.dylib" '@loader_path/libDA.dylib' -DTAG="'A'" -DPREFIX=dso_a
mkdylib "$fx/fixtures/dso_lib.c" "$dd/libDB.dylib" '@loader_path/libDB.dylib' -DTAG="'B'" -DPREFIX=dso_b
mkexe "$dd/dso_sel" "$fx/fixtures/dso_finalize_main.c" "$dd/libDA.dylib" "$dd/libDB.dylib"
expect_ok d93_selective_dso_finalize $'PRE\nA3\nA2\nA1\nMID\nB2\nB1\nEND_MAIN\nNUL\nAX\nTLB\nTLA\n' "$dd/dso_sel"

mkdylib "$fx/fixtures/term_lib.c" "$dd/libIA.dylib" '@loader_path/libIA.dylib' -DTAG="'a'" -DREG_CXA=1 -DREG_ATEXIT=1 -DNO_TERM=1
mkdylib "$fx/fixtures/term_lib.c" "$dd/libIB.dylib" '@loader_path/libIB.dylib' -DTAG="'b'" -DREG_CXA=1 -DREG_ATEXIT=1 -DNO_TERM=1 "$dd/libIA.dylib"
mkexe "$dd/two_lib_lifo" -DNO_ROOT_TERM=1 "$fx/fixtures/term_main.c" "$dd/libIB.dylib"
expect_ok d93_two_lib_interleaved_lifo $'Ia\nIb\nMAIN\nSb\nCb\nSa\nCa\n' "$dd/two_lib_lifo"

mkexe "$dd/repeat_null" "$fx/fixtures/d93_repeat_null.c"
expect_ok d93_same_fn_repeat_and_null_reject $'MAIN calls_before=0\nSM\nSM\nSM\nM1\nM3\nM2\nM1\n' "$dd/repeat_null"

mkexe "$dd/reg_in_cb" "$fx/fixtures/d93_reg_in_cb.c"
expect_ok d93_register_inside_callback_lifo $'MAIN\nY1\nY2 reg=0,0\nZ_STD\nZ_CXA\nX\nT_STATIC\n' "$dd/reg_in_cb"

mkexe "$dd/fin_in_cb" "$fx/fixtures/d93_finalize_in_cb.c"
expect_ok d93_reentrant_finalize_in_callback $'MAIN\nB_IN\nA\nT_STATIC\nB_OUT\nAFTER_FIN\n' "$dd/fin_in_cb"

mkexe "$dd/exit_diff" "$fx/fixtures/exit_diff.c"
guest "$work/d93_exit42_runs_dtors_and_flush.out" "$dd/exit_diff" e
check_exact d93_exit42_runs_dtors_and_flush 42 $'DTOR_AT\nDTOR_CXA\nTERM_MAIN\nBUFFERED_STDOUT_TEXT'
guest "$work/d93_exit43_skips_dtors_and_flush.out" "$dd/exit_diff" u
check_exact d93_exit43_skips_dtors_and_flush 43 ''

mkexe "$dd/rec_exit" "$fx/fixtures/recursive_exit.c"
guest "$work/d93_recursive_exit_in_callback.out" "$dd/rec_exit"
check_exact d93_recursive_exit_in_callback 77 $'B_START\n'

mkexe "$dd/nonzero_cb" -DNO_ROOT_TERM=1 -DMAIN_REG=1 -DMAIN_RET=23 "$fx/fixtures/term_main.c"
guest "$work/d93_nonzero_return_callbacks.out" "$dd/nonzero_cb"
check_exact d93_nonzero_return_callbacks 23 $'MAIN\nSM\nCM\n'

# ---------------------------------------------------------------------------
# Host unit tests (direct link of compat/lifecycle.cpp with GCC and Clang).
# ---------------------------------------------------------------------------
run_host() { # name compiler
    local name=$1 cxx=$2
    local hdir="$work/host-$name"
    mkdir -p "$hdir/home" "$hdir/tmp"
    if ! "$cxx" -std=c++17 -O2 -Wall -Wextra -Werror -pthread -I"$root/compat" \
         "$fx/host_test.cpp" "$root/compat/lifecycle.cpp" -o "$hdir/host_test" 2>"$hdir/compile.log"; then
        echo "FAIL lifecycle_$name: compile failed: $(short_diag "$hdir/compile.log")" >&2
        failed=$((failed + 1))
        return
    fi
    local rc=0
    ( cd "$hdir" && ulimit -c 0 && HOME="$hdir/home" TMPDIR="$hdir/tmp" timeout 10 ./host_test ) \
        </dev/null >"$hdir/run.log" 2>&1 || rc=$?
    if [[ $rc -eq 0 ]] && grep -Fq 'host_test summary: passed=8 failed=0' "$hdir/run.log"; then
        echo "PASS lifecycle_$name (host subtests: $(grep -c '^host_subtest PASS' "$hdir/run.log"))"
        passed=$((passed + 1))
    else
        echo "FAIL lifecycle_$name: rc=$rc diag=$(short_diag "$hdir/run.log")" >&2
        failed=$((failed + 1))
    fi
}
run_host host_gcc g++
run_host host_clang clang++

echo "lifecycle summary: passed=$passed failed=$failed runner=$runner"
[[ $failed -eq 0 ]]
