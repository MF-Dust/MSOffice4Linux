#!/usr/bin/env bash
# D12 cross-library Mach-O C++ exception bridge tests.
# Usage: bash tests/compat/unwind/run.sh [runner-absolute-path]
# - With $1: tests the given macho-run binary (must already have bridge merged).
# - Without $1: copies compat/ into a private temp dir, applies integration.patch
#   and builds a private runner with `make -j2` and independent OUT/HOME/TMPDIR.
#   No -rdynamic is needed (bridge uses dlopen/dlsym on SONAMEs + libgcc frame API).
# Every guest exception run executes in a fresh subprocess directory with
# ulimit -c 0, timeout <= 10s, stdin </dev/null and isolated HOME/TMPDIR.
set -uo pipefail

unwind_dir=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$unwind_dir/../../.." && pwd -P)
runner_arg=${1:-}

work_base=${UNWIND_WORK_ROOT:-${TMPDIR:-/tmp}}
work=$(mktemp -d "$work_base/d12-unwind.XXXXXX")
work=$(realpath "$work")
if [[ ${KEEP_UNWIND_WORK:-0} != 1 ]]; then
    trap 'rm -rf "$work"' EXIT
else
    echo "keeping work dir: $work" >&2
fi
mkdir -p "$work/home" "$work/tmp"

if [[ -z $runner_arg ]]; then
    mkdir -p "$work/private-src"
    cp -a "$root/compat" "$work/private-src/compat"
    if ! patch -s -p1 -d "$work/private-src" < "$unwind_dir/integration.patch"; then
        echo "FAIL self_build_integration_patch failed to apply cleanly" >&2
        exit 1
    fi
    build_cxx=${UNWIND_BUILD_CXX:-g++}
    build_cc=${UNWIND_BUILD_CC:-gcc}
    mkdir -p "$work/build-out"
    if HOME="$work/home" TMPDIR="$work/tmp" make -j2 -C "$work/private-src/compat" \
        CXX="$build_cxx" CC="$build_cc" OUT="$work/build-out" \
        > "$work/private_make.log" 2>&1; then
        runner="$work/build-out/macho-run"
        echo "BUILT private runner with $build_cxx: $runner"
    else
        tail -n 40 "$work/private_make.log" >&2
        echo "FAIL self_build_runner make failed" >&2
        exit 1
    fi
else
    if [[ ! -x $runner_arg ]]; then
        echo "FAIL runner not executable: $runner_arg" >&2
        exit 1
    fi
    runner=$(realpath "$runner_arg")
fi
src_compat=${COMPAT_SRC_DIR:-"$root/compat"}

passed=0
failed=0
skipped=0
pass() { passed=$((passed + 1)); printf 'PASS %s\n' "$1"; }
fail() { failed=$((failed + 1)); printf 'FAIL %s: %s\n' "$1" "$2" >&2; }
skip() { skipped=$((skipped + 1)); printf 'SKIP %s (%s)\n' "$1" "$2"; }

# Run a command in its own fresh cwd/home/tmp with core dumps off and timeout.
# Sets LAST_RC, LAST_STDOUT, LAST_STDERR.
run_iso() {
    local tag=$1
    shift
    local d="$work/runs/$tag.$(date +%s%N)"
    mkdir -p "$d/cwd" "$d/home" "$d/tmp"
    LAST_STDOUT="$d/stdout.log"
    LAST_STDERR="$d/stderr.log"
    (cd "$d/cwd" && ulimit -c 0 && HOME="$d/home" TMPDIR="$d/tmp" \
        timeout -k 2 10 "$@" </dev/null > "$LAST_STDOUT" 2> "$LAST_STDERR")
    LAST_RC=$?
}

# 1. Host bridge compilation with zero warnings under GCC and Clang.
for spec in "g++:gcc" "clang++:clang"; do
    comp=${spec%%:*}
    tag=${spec#*:}
    if "$comp" -std=c++17 -O2 -Wall -Wextra -Werror -fexceptions \
        $(llvm-config --cxxflags) -c "$src_compat/unwind_macho.cpp" \
        -o "$work/unwind_${tag}.o" > "$work/warn_${tag}.log" 2>&1; then
        pass "unwind_zero_warnings_${tag}"
    else
        cat "$work/warn_${tag}.log" >&2
        fail "unwind_zero_warnings_${tag}" "compiler warnings/errors"
    fi
done

# 2. Build guest fixtures and combined libSystem tbd + libcxx tbd.
gdir="$work/guest"
mkdir -p "$gdir"
tbd_sys="$work/libSystemExt.tbd"
if python3 -B - "$root/tests/compat/libSystem.tbd" "$tbd_sys" <<'PY'
import re, sys
src, dst = sys.argv[1], sys.argv[2]
orig = open(src).read()
m = re.search(r"symbols:\s*\[(.*?)\]", orig, re.S)
assert m
syms = [s.strip() for s in m.group(1).replace("\n", " ").split(",") if s.strip()]
for s in ("__Unwind_Resume", "_pthread_create", "_pthread_join"):
    if s not in syms:
        syms.append(s)
open(dst, "w").write(orig[:m.start()] + "symbols: [ " + ", ".join(syms) + " ]" + orig[m.end():])
PY
then
    pass unwind_libsystem_tbd_merge
else
    fail unwind_libsystem_tbd_merge "failed generating libSystem tbd"
fi

tc=(clang++ -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -fexceptions
    -fvisibility=default -O1 -Wall -Wextra -I"$unwind_dir")
build_guests() {
    "${tc[@]}" -dynamiclib "$unwind_dir/lib_c.cpp" "$tbd_sys" "$unwind_dir/libcxx.tbd" \
        -Wl,-install_name,@loader_path/libUnwindC.dylib -o "$gdir/libUnwindC.dylib" || return 1
    "${tc[@]}" -dynamiclib "$unwind_dir/lib_b.cpp" "$gdir/libUnwindC.dylib" "$tbd_sys" "$unwind_dir/libcxx.tbd" \
        -Wl,-install_name,@loader_path/libUnwindB.dylib -o "$gdir/libUnwindB.dylib" || return 1
    "${tc[@]}" -dynamiclib "$unwind_dir/lib_a.cpp" "$gdir/libUnwindB.dylib" "$gdir/libUnwindC.dylib" "$tbd_sys" "$unwind_dir/libcxx.tbd" \
        -Wl,-install_name,@loader_path/libUnwindA.dylib -o "$gdir/libUnwindA.dylib" || return 1
    "${tc[@]}" "$unwind_dir/stage1_main.cpp" "$tbd_sys" "$unwind_dir/libcxx.tbd" -o "$gdir/stage1_main" || return 1
    "${tc[@]}" "$unwind_dir/guest_main.cpp" "$gdir/libUnwindA.dylib" "$gdir/libUnwindB.dylib" "$gdir/libUnwindC.dylib" "$tbd_sys" "$unwind_dir/libcxx.tbd" -o "$gdir/main2" || return 1
    "${tc[@]}" "$unwind_dir/stage3_main.cpp" "$gdir/libUnwindA.dylib" "$gdir/libUnwindB.dylib" "$gdir/libUnwindC.dylib" "$tbd_sys" "$unwind_dir/libcxx.tbd" -o "$gdir/stage3_main" || return 1
    "${tc[@]}" "$unwind_dir/uncaught_main.cpp" "$tbd_sys" "$unwind_dir/libcxx.tbd" -o "$gdir/uncaught_main" || return 1
    "${tc[@]}" "$unwind_dir/mt_throw_main.cpp" "$gdir/libUnwindB.dylib" "$gdir/libUnwindC.dylib" "$tbd_sys" "$unwind_dir/libcxx.tbd" -o "$gdir/mt_throw_main" || return 1
}
# Separate -fomit-frame-pointer dylib to exercise STACK_IMMD (0x02) and
# STACK_IND (0x03) compact unwind modes with saved-register permutations.
if clang++ -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -fexceptions \
    -fvisibility=default -fomit-frame-pointer -O1 -Wall -Wextra -I"$unwind_dir" \
    -dynamiclib "$unwind_dir/frameless_lib.cpp" "$tbd_sys" "$unwind_dir/libcxx.tbd" \
    -Wl,-install_name,@loader_path/libUnwindFl.dylib -o "$gdir/libUnwindFl.dylib" \
    > "$work/fl_build.log" 2>&1 &&
   clang++ -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -fexceptions \
    -fvisibility=default -O1 -Wall -Wextra -I"$unwind_dir" \
    "$unwind_dir/frameless_main.cpp" "$gdir/libUnwindFl.dylib" "$tbd_sys" "$unwind_dir/libcxx.tbd" \
    -o "$gdir/fl_main" >> "$work/fl_build.log" 2>&1; then
    pass unwind_frameless_fixtures_build
else
    cat "$work/fl_build.log" >&2
    fail unwind_frameless_fixtures_build "frameless guest build failed"
fi

if build_guests > "$work/guest_build.log" 2>&1; then
    pass unwind_guest_fixtures_build
else
    cat "$work/guest_build.log" >&2
    fail unwind_guest_fixtures_build "guest fixture compilation failed"
fi

# 3. Verify exact Mach-O import symbol spellings and no libc++/std imports.
if [[ -f $gdir/main2 ]] && python3 -B - "$gdir" <<'PY'
import subprocess, sys
gdir = sys.argv[1]
def undef(p):
    return set(subprocess.check_output(["llvm-nm", "-u", p], text=True).split())
u1 = undef(f"{gdir}/stage1_main")
assert "___cxa_throw" in u1 and "___cxa_begin_catch" in u1 and "___cxa_end_catch" in u1, u1
assert "___gxx_personality_v0" in u1 and "__ZTIi" in u1, u1
um = undef(f"{gdir}/main2")
for s in ("___cxa_throw", "___gxx_personality_v0",
          "__Unwind_Resume", "__ZTVN10__cxxabiv117__class_type_infoE",
          "__ZTVN10__cxxabiv120__si_class_type_infoE"):
    assert s in um, (s, um)
u3 = undef(f"{gdir}/stage3_main")
ua = undef(f"{gdir}/libUnwindA.dylib")
ub = undef(f"{gdir}/libUnwindB.dylib")
assert "__ZTVN10__cxxabiv121__vmi_class_type_infoE" in ub, ub
assert "___cxa_rethrow" in ua, ua
assert "___cxa_guard_acquire" in ub and "___cxa_guard_abort" in ub and "___cxa_guard_release" in ub, ub
# No libc++ (libc++) std symbols or libc++abi-specific symbols imported.
for p in ("stage1_main", "main2", "stage3_main", "libUnwindA.dylib", "libUnwindB.dylib", "libUnwindC.dylib"):
    for s in undef(f"{gdir}/{p}"):
        assert "__ZNSt3__1" not in s and "libc++abi" not in s, (p, s)
PY
then
    pass unwind_guest_macho_symbols
else
    fail unwind_guest_macho_symbols "unexpected guest undefined symbols"
fi

# 4. Runner --exports must expose every bindings.txt (library, symbol) pair.
run_iso exports "$runner" --exports
if [[ $LAST_RC -eq 0 ]] && python3 -B - "$unwind_dir/bindings.txt" "$LAST_STDOUT" <<'PY'
import re, sys
btxt, exp = sys.argv[1], sys.argv[2]
pairs = {(r[0], r[1]) for r in (l.rstrip("\n").split("\t") for l in open(exp) if l.strip()) if len(r) >= 2}
missing = []
for line in open(btxt):
    line = line.strip()
    if not line.startswith("BIND("):
        continue
    lib = "system_lib" if line.startswith("BIND(system_lib") else re.match(r'BIND\("([^"]+)"', line).group(1)
    sym = re.search(r'"(__[^"]+)"', line).group(1)
    if lib == "system_lib":
        lib = "/usr/lib/libSystem.B.dylib"
    if (lib, sym) not in pairs:
        missing.append((lib, sym))
assert not missing, missing
PY
then
    pass unwind_runner_exports_match_bindings
else
    cat "$LAST_STDOUT" >&2
    fail unwind_runner_exports_match_bindings "missing bound exception exports (rc=$LAST_RC)"
fi

# 5. Stage 1 minimal single-module loop.
run_iso stage1 "$runner" "$gdir/stage1_main"
if [[ $LAST_RC -eq 0 ]] && grep -q '^STAGE1_CAUGHT=42 steps=11$' "$LAST_STDOUT" && [[ ! -s $LAST_STDERR ]]; then
    pass unwind_stage1_int_catch
else
    cat "$LAST_STDOUT" "$LAST_STDERR" >&2
    fail unwind_stage1_int_catch "rc=$LAST_RC"
fi

# 6. Non-exec preflight must succeed without registering/running code.
run_iso preflight "$runner" --preflight "$gdir/main2"
if [[ $LAST_RC -eq 0 ]] && grep -q '"ok": true' "$LAST_STDOUT" && ! grep -q 'CASE' "$LAST_STDOUT"; then
    pass unwind_preflight_nonexec_ok
else
    fail unwind_preflight_nonexec_ok "rc=$LAST_RC"
fi

# 7. Stage 2 cross-library throw/catch + rethrow + MI/RTTI + exact dtor trace.
run_iso stage2 "$runner" "$gdir/main2"
if [[ $LAST_RC -eq 0 ]] && grep -q '^STAGE2_GUEST_OK$' "$LAST_STDOUT" && [[ ! -s $LAST_STDERR ]]; then
    pass unwind_stage2_cross_lib_types_dtor_rethrow
else
    cat "$LAST_STDOUT" "$LAST_STDERR" >&2
    fail unwind_stage2_cross_lib_types_dtor_rethrow "rc=$LAST_RC"
fi

# 8. 20 fresh independent processes for Stage 2: all rc=0, empty stderr.
ok20=1
for i in $(seq 1 20); do
    run_iso "stage2_run$i" "$runner" "$gdir/main2"
    if [[ $LAST_RC -ne 0 ]] || ! grep -q '^STAGE2_GUEST_OK$' "$LAST_STDOUT" || [[ -s $LAST_STDERR ]]; then
        ok20=0
        cat "$LAST_STDOUT" "$LAST_STDERR" >&2
        break
    fi
done
if [[ $ok20 -eq 1 ]]; then
    pass unwind_stage2_20_processes_stable
else
    fail unwind_stage2_20_processes_stable "one of 20 independent runs failed"
fi

# 9. Stage 3 guard abort/retry (sequential, cross-thread, 6-thread races) + A->B->C chain.
run_iso stage3 "$runner" "$gdir/stage3_main"
if [[ $LAST_RC -eq 0 ]] && grep -q '^STAGE3_GUEST_OK$' "$LAST_STDOUT" && [[ ! -s $LAST_STDERR ]]; then
    pass unwind_stage3_guard_retry_and_deep_chain
else
    cat "$LAST_STDOUT" "$LAST_STDERR" >&2
    fail unwind_stage3_guard_retry_and_deep_chain "rc=$LAST_RC"
fi

# 10. Concurrent multi-thread throw/catch stress on worker stacks.
run_iso mt_stress "$runner" "$gdir/mt_throw_main"
if [[ $LAST_RC -eq 0 ]] && grep -q '^MT_THROW_STRESS_OK threads=6 iters_each=200 total=1200$' "$LAST_STDOUT" && [[ ! -s $LAST_STDERR ]]; then
    pass unwind_multithread_concurrent_throw_catch
else
    cat "$LAST_STDOUT" "$LAST_STDERR" >&2
    fail unwind_multithread_concurrent_throw_catch "rc=$LAST_RC"
fi

# 11. Negative: uncaught guest exception must NOT return 0 (explicit runtime failure).
run_iso uncaught "$runner" "$gdir/uncaught_main"
if [[ $LAST_RC -ne 0 && $LAST_RC -ne 126 ]] && grep -q 'terminate called' "$LAST_STDERR"; then
    pass "unwind_uncaught_exception_fails_nonzero_rc$LAST_RC"
else
    cat "$LAST_STDOUT" "$LAST_STDERR" >&2
    fail unwind_uncaught_exception_fails_nonzero "rc=$LAST_RC (expected nonzero non-126 with runtime terminate)"
fi

# 12. Negative: malformed/unsupported __unwind_info rejected before guest code (rc=126).
mkdir -p "$work/neg"
if python3 -B - "$gdir" "$work/neg" <<'PY'
import pathlib, shutil, struct, sys
src, dst = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
def uw_foff(path):
    data = bytearray(path.read_bytes())
    ncmds = struct.unpack_from('<I', data, 16)[0]; off = 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<II', data, off)
        if cmd == 0x19:
            ns = struct.unpack_from('<I', data, off+64)[0]; so = off+72
            for _ in range(ns):
                sn = bytes(data[so:so+16]).split(b'\0',1)[0].decode()
                foff = struct.unpack_from('<I', data, so+48)[0]
                if sn == '__unwind_info':
                    return data, foff
                so += 80
        off += cmdsize
    raise RuntimeError("no __unwind_info")
for case, pos, val in [('case_version', 0, 99), ('case_index_oob', 24, 0xfffffff0)]:
    d = dst / case
    shutil.copytree(src, d)
    data, off = uw_foff(d / 'libUnwindC.dylib')
    struct.pack_into('<I', data, off + pos, val)
    (d / 'libUnwindC.dylib').write_bytes(data)
PY
then
    okneg=1
    for case in case_version case_index_oob; do
        run_iso "neg_$case" "$runner" "$work/neg/$case/main2"
        # Note: running with exe path in $work/neg/$case but cwd in isolated dir is fine
        # because loader resolves @loader_path relative to executable real path.
        if [[ $LAST_RC -ne 126 ]] || ! grep -q 'unwind bridge:' "$LAST_STDERR" || grep -q 'CASE1' "$LAST_STDOUT"; then
            okneg=0
            cat "$LAST_STDOUT" "$LAST_STDERR" >&2
        fi
    done
    if [[ $okneg -eq 1 ]]; then
        pass unwind_malformed_unwind_info_rejected_126
    else
        fail unwind_malformed_unwind_info_rejected_126 "expected rc=126 bridge diagnostic before main"
    fi
else
    fail unwind_malformed_unwind_info_rejected_126 "failed to create corrupted fixtures"
fi

# 12b. Verify frameless dylib compact encodings contain modes 0x02 and 0x03 and run them.
if [[ -f $gdir/libUnwindFl.dylib ]] && python3 -B - "$gdir/libUnwindFl.dylib" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read()
ncmds = struct.unpack_from("<I", data, 16)[0]
off = 32; uw = None
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from("<II", data, off)
    if cmd == 0x19:
        ns = struct.unpack_from("<I", data, off + 64)[0]; so = off + 72
        for _ in range(ns):
            sn = data[so:so+16].split(b"\0", 1)[0].decode()
            addr, size = struct.unpack_from("<QQ", data, so + 32)
            foff = struct.unpack_from("<I", data, so + 48)[0]
            if sn == "__unwind_info":
                uw = data[foff:foff+size]
            so += 80
    off += cmdsize
assert uw is not None
ver, ceOff, ceCnt, pOff, pCnt, iOff, iCnt = struct.unpack_from("<7I", uw, 0)
modes = set()
for k in range(iCnt - 1):
    fo, po, lo = struct.unpack_from("<3I", uw, iOff + 12*k)
    kind, epo, ec = struct.unpack_from("<IHH", uw, po)
    if kind == 2:
        for j in range(ec):
            _, enc = struct.unpack_from("<II", uw, po + epo + 8*j)
            modes.add(enc & 0x0f000000)
    elif kind == 3:
        encpo = struct.unpack_from("<H", uw, po + 8)[0]
        for j in range(ec):
            ent = struct.unpack_from("<I", uw, po + epo + 4*j)[0]
            eidx = ent >> 24
            if eidx < ceCnt:
                enc = struct.unpack_from("<I", uw, ceOff + 4*eidx)[0]
            else:
                enc = struct.unpack_from("<I", uw, po + encpo + 4*(eidx - ceCnt))[0]
            modes.add(enc & 0x0f000000)
assert 0x02000000 in modes and 0x03000000 in modes, modes
PY
then
    pass unwind_compact_modes_stack_immd_ind_present
else
    fail unwind_compact_modes_stack_immd_ind_present "expected 0x02 and 0x03 compact modes in libUnwindFl"
fi
run_iso frameless "$runner" "$gdir/fl_main"
if [[ $LAST_RC -eq 0 ]] && grep -q '^FRAMELESS_STACK_IMMD_IND_OK$' "$LAST_STDOUT" && [[ ! -s $LAST_STDERR ]]; then
    pass unwind_frameless_immd_ind_throw_catch
else
    cat "$LAST_STDOUT" "$LAST_STDERR" >&2
    fail unwind_frameless_immd_ind_throw_catch "rc=$LAST_RC"
fi

# 13. Host multi-load/unload driver (50 cycles + preflight) and ASan/UBSan bridge build.
obj_dir=$(dirname "$runner")
# Query exact OBJS list from compat/Makefile without building any target in obj_dir.
objs_line=$(make -s -C "$src_compat" OUT="$obj_dir" -f /dev/stdin print_objs <<'EOF_MAKE'
include Makefile
print_objs:
	@echo $(OBJS)
EOF_MAKE
)
read -r -a all_objs <<< "$objs_line"
base_objs=()
for o in "${all_objs[@]}"; do
    [[ $o == */macho_run.o || $o == */unwind_macho.o ]] && continue
    base_objs+=("$o")
done
llvm_cxx=$(llvm-config --cxxflags)
llvm_libs=$(llvm-config --ldflags --libs object --system-libs)
pkg_libs=$(pkg-config --libs cairo-pdf libpng icu-i18n icu-uc libxml-2.0 fontconfig freetype2 harfbuzz cairo-ft)
link_extras="-lz -lsqlite3 -ljpeg -lcrypto -lresolv -lm -pthread"

if clang++ $llvm_cxx -O1 -g -Wall -Wextra -fexceptions -I"$src_compat" \
    -o "$work/host_driver_plain" "$unwind_dir/host_driver.cpp" \
    "${base_objs[@]}" "$obj_dir/unwind_macho.o" \
    $llvm_libs $pkg_libs $link_extras > "$work/host_plain_build.log" 2>&1; then
    run_iso host_plain "$work/host_driver_plain" "$gdir/main2" "$gdir/stage3_main"
    if [[ $LAST_RC -eq 0 ]] && grep -q '^HOSTDRV_OK$' "$LAST_STDOUT" && ! grep -qE 'AddressSanitizer|runtime error:' "$LAST_STDERR"; then
        pass unwind_host_50_load_unload_cycles
    else
        tail -n 30 "$LAST_STDOUT" "$LAST_STDERR" >&2
        fail unwind_host_50_load_unload_cycles "rc=$LAST_RC"
    fi
else
    tail -n 30 "$work/host_plain_build.log" >&2
    fail unwind_host_50_load_unload_cycles "host_driver build failed"
fi

# shellcheck disable=SC2086
if clang++ $llvm_cxx -O1 -g -fexceptions -fsanitize=address,undefined -fno-omit-frame-pointer -I"$src_compat" \
    -c "$src_compat/unwind_macho.cpp" -o "$work/unwind_macho_asan.o" > "$work/asan_c.log" 2>&1 &&
   clang++ $llvm_cxx -O1 -g -fexceptions -fsanitize=address,undefined -fno-omit-frame-pointer -I"$src_compat" \
    -o "$work/host_driver_asan" "$unwind_dir/host_driver.cpp" \
    "${base_objs[@]}" "$work/unwind_macho_asan.o" \
    $llvm_libs $pkg_libs $link_extras -fsanitize=address,undefined > "$work/asan_link.log" 2>&1; then
    mkdir -p "$work/asan-run/home" "$work/asan-run/tmp" "$work/asan-run/cwd"
    (cd "$work/asan-run/cwd" && ulimit -c 0 && HOME="$work/asan-run/home" TMPDIR="$work/asan-run/tmp" \
        ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
        timeout -k 2 30 "$work/host_driver_asan" "$gdir/main2" "$gdir/stage3_main" </dev/null \
        > "$work/asan.out" 2> "$work/asan.err")
    arc=$?
    if [[ $arc -eq 0 ]] && grep -q '^HOSTDRV_OK$' "$work/asan.out" && \
       ! grep -qE 'AddressSanitizer|LeakSanitizer|runtime error:' "$work/asan.err"; then
        pass unwind_bridge_asan_ubsan_50_cycles_clean
    else
        tail -n 40 "$work/asan.out" "$work/asan.err" >&2
        fail unwind_bridge_asan_ubsan_50_cycles_clean "rc=$arc"
    fi
else
    tail -n 20 "$work/asan_c.log" "$work/asan_link.log" >&2
    fail unwind_bridge_asan_ubsan_50_cycles_clean "asan build unavailable (hard failure, not skipped)"
fi

echo "SUMMARY unwind passed=$passed failed=$failed skipped=$skipped"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
