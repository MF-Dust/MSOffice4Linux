#!/usr/bin/env bash
# Black-box fixtures: real MH_DYLIB dependency graphs and MH_EXECUTE guests.
# Usage: bash tests/compat/dylib/run.sh /absolute/path/to/macho-run
set -eEuo pipefail

if [[ $# -ne 1 || $1 != /* ]]; then
    echo "usage: $0 <absolute-runner-path>" >&2
    exit 2
fi
if [[ ! -x $1 || ! -f $1 ]]; then
    echo "runner is not an executable file: $1" >&2
    exit 2
fi
runner=$(realpath "$1")

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)
sdk=$root/tests/compat

work=$(realpath "$(mktemp -d)")
trap 'rm -rf -- "$work"' EXIT
trap 'rc=$?; echo "FAIL dylib_build: unexpected error at line $LINENO (rc=$rc)" >&2' ERR

cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
    -fstack-protector-strong -I"$root/compat/include" -I"$sdk/include" -L"$sdk")

mkdylib() { # src out install_name [extra clang args...]
    local src=$1 out=$2 id=$3
    shift 3
    "${cc[@]}" -dynamiclib -Wl,-install_name,"$id" "$@" "$src" -lSystem -o "$out"
}

mkexe() { # out src/dylib args...
    local out=$1
    shift
    "${cc[@]}" "$@" -lSystem -o "$out"
}

last_rc=0
guest() { # cwd out exe
    local cwd=$1 out=$2 exe=$3
    last_rc=0
    ( cd "$cwd" && exec timeout 10 "$runner" "$exe" ) </dev/null >"$out" 2>&1 || last_rc=$?
}

short_diag() {
    local line=''
    IFS= read -r line < "$1" || true
    printf '%.300s' "$line"
}

check_output() { # case out expected-rc exact-text
    local name=$1 out=$2 rc=$3 exact=$4
    if [[ $last_rc -eq $rc ]] && cmp -s "$out" <(printf '%s\n' "$exact"); then
        echo "PASS dylib_$name"
        passed=$((passed + 1))
    else
        echo "FAIL dylib_$name: rc=$last_rc expected_rc=$rc expected='$exact' diag=$(short_diag "$out")" >&2
        failed=$((failed + 1))
    fi
}

expect_ok() { # case cwd out exact-text exe
    guest "$2" "$3" "$5"
    check_output "$1" "$3" 0 "$4"
}

expect_reject() { # case cwd out phrase exe
    local name=$1 cwd=$2 out=$3 phrase=$4 exe=$5
    guest "$cwd" "$out" "$exe"
    if [[ $last_rc -ne 126 ]]; then
        echo "FAIL dylib_$name: rc=$last_rc expected_rc=126 diag=$(short_diag "$out")" >&2
        failed=$((failed + 1))
        return 0
    fi
    if ! grep -Fq "macho-run: $phrase" "$out"; then
        echo "FAIL dylib_$name: rc=$last_rc missing phrase '$phrase' diag=$(short_diag "$out")" >&2
        failed=$((failed + 1))
        return 0
    fi
    if [[ $(wc -l < "$out") -ne 1 ]] || grep -Eq 'MAIN_RAN|CTOR_RAN' "$out"; then
        echo "FAIL dylib_$name: rc=$last_rc unexpected output before rejection diag=$(short_diag "$out")" >&2
        failed=$((failed + 1))
        return 0
    fi
    echo "PASS dylib_$name"
    passed=$((passed + 1))
}

setup_tiny_dir() { # Negative cases must report if main ever runs.
    local dir=$1
    mkdir -p "$dir"
    cp "$work/template/libTiny.dylib" "$dir/libTiny.dylib"
    cp "$work/template/negative" "$dir/guest"
}

passed=0
failed=0

# Reusable template pair (normal bind _delta, lazy bind _plus, dylib-internal rebase).
mkdir -p "$work/template" "$work/run-cwd"
mkdylib "$fx/tiny_math.c" "$work/template/libTiny.dylib" '@loader_path/libTiny.dylib'
mkexe "$work/template/guest" "$fx/tiny_main.c" "$work/template/libTiny.dylib"
mkexe "$work/template/negative" "$fx/neg_main.c" "$work/template/libTiny.dylib"

# Decoy cwd library with the same install name but different initial state.
decoy_cwd="$work/decoy cwd 中文"
mkdir -p "$decoy_cwd"
mkdylib "$fx/tiny_math.c" "$decoy_cwd/libTiny.dylib" '@loader_path/libTiny.dylib' -DTINY_DECOY

# 1. Function + data exports, in-library rebase, normal and eager lazy binds.
expect_ok basic "$work/run-cwd" "$work/basic.out" 'D1_OK 44' "$work/template/guest"

# 2. Directory with spaces and CJK characters; cwd holds a decoy libTiny.dylib.
udir="$work/目录 with space/子目录 中文"
mkdir -p "$udir"
cp "$work/template/libTiny.dylib" "$udir/libTiny.dylib"
cp "$work/template/guest" "$udir/guest"
expect_ok cwd_unicode "$decoy_cwd" "$work/cwd_unicode.out" 'D1_OK 44' "$udir/guest"

# 3-4. Two libraries sharing an export name and independent state, both link orders.
ddir="$work/dual"
mkdir -p "$ddir"
mkdylib "$fx/alpha_lib.c" "$ddir/libAlpha.dylib" '@loader_path/libAlpha.dylib'
mkdylib "$fx/beta_lib.c" "$ddir/libBeta.dylib" '@loader_path/libBeta.dylib'
mkexe "$ddir/guest_ab" "$fx/dual_main.c" "$ddir/libAlpha.dylib" "$ddir/libBeta.dylib"
mkexe "$ddir/guest_ba" -DREV "$fx/dual_main.c" "$ddir/libBeta.dylib" "$ddir/libAlpha.dylib"
expect_ok dual_ordinal "$work/run-cwd" "$work/dual_ab.out" 'D1_MULTI_OK' "$ddir/guest_ab"
expect_ok dual_ordinal_rev "$work/run-cwd" "$work/dual_ba.out" 'D1_MULTI_REV_OK' "$ddir/guest_ba"

# 5. Dependency moved out of the executable's directory.
n="$work/neg/missing-library"
setup_tiny_dir "$n"
mkdir -p "$work/relocated"
mv "$n/libTiny.dylib" "$work/relocated/libTiny.dylib"
expect_reject missing_library "$decoy_cwd" "$work/missing_library.out" \
    'missing library: @loader_path/libTiny.dylib' "$n/guest"

# 6. Dependency replaced by a self-built MH_EXECUTE of the wrong file type.
mkexe "$work/dummy-exe" "$fx/dummy_exe.c"
n="$work/neg/wrong-type"
setup_tiny_dir "$n"
cp "$work/dummy-exe" "$n/libTiny.dylib"
expect_reject wrong_type "$work/run-cwd" "$work/wrong_type.out" \
    'expected a two-level dylib' "$n/guest"

# 7. Valid MH_DYLIB whose LC_ID_DYLIB does not match the requested install name.
mkdylib "$fx/tiny_math.c" "$work/wrong_id.dylib" '@loader_path/libWrongID.dylib'
n="$work/neg/invalid-id"
setup_tiny_dir "$n"
cp "$work/wrong_id.dylib" "$n/libTiny.dylib"
expect_reject invalid_id "$work/run-cwd" "$work/invalid_id.out" \
    'invalid dylib ID' "$n/guest"

# 8. Symlink dependency (target is a real dylib outside the executable directory).
n="$work/neg/symlink"
setup_tiny_dir "$n"
mkdir -p "$work/symlink-target"
mv "$n/libTiny.dylib" "$work/symlink-target/libTiny.dylib"
ln -s "$work/symlink-target/libTiny.dylib" "$n/libTiny.dylib"
expect_reject symlink "$work/run-cwd" "$work/symlink.out" \
    'invalid library path: @loader_path/libTiny.dylib' "$n/guest"

# 9. Subdirectory in @loader_path install name (file exists at that subpath).
n="$work/neg/subdir"
mkdir -p "$n/sub"
mkdylib "$fx/tiny_math.c" "$n/sub/libTiny.dylib" '@loader_path/sub/libTiny.dylib'
mkexe "$n/guest" "$fx/neg_main.c" "$n/sub/libTiny.dylib"
expect_reject subdir_path "$work/run-cwd" "$work/subdir.out" \
    'invalid library path: @loader_path/sub/libTiny.dylib' "$n/guest"

# 10. Directory traversal in @loader_path install name (file exists in parent).
mkdir -p "$work/neg/dotdot/app"
mkdylib "$fx/tiny_math.c" "$work/neg/dotdot/libTiny.dylib" '@loader_path/../libTiny.dylib'
mkexe "$work/neg/dotdot/app/guest" "$fx/neg_main.c" "$work/neg/dotdot/libTiny.dylib"
expect_reject dotdot_path "$work/run-cwd" "$work/dotdot.out" \
    'invalid library path: @loader_path/../libTiny.dylib' "$work/neg/dotdot/app/guest"

# 11. Non-.dylib extension (file exists next to the executable).
n="$work/neg/bad-suffix"
mkdir -p "$n"
mkdylib "$fx/tiny_math.c" "$n/libTiny.so" '@loader_path/libTiny.so'
mkexe "$n/guest" "$fx/neg_main.c" "$n/libTiny.so"
expect_reject bad_suffix "$work/run-cwd" "$work/bad_suffix.out" \
    'invalid library path: @loader_path/libTiny.so' "$n/guest"

# 12-13. @rpath has no implicit search directory; @executable_path uses the real executable.
n="$work/neg/rpath-prefix"
mkdir -p "$n"
mkdylib "$fx/tiny_math.c" "$n/libTiny.dylib" '@rpath/libTiny.dylib'
mkexe "$n/guest" "$fx/neg_main.c" "$n/libTiny.dylib"
expect_reject rpath_unset "$decoy_cwd" "$work/rpath_unset.out" \
    'missing library: @rpath/libTiny.dylib required by ' "$n/guest"

n="$work/neg/exec-prefix"
mkdir -p "$n"
mkdylib "$fx/tiny_math.c" "$n/libTiny.dylib" '@executable_path/libTiny.dylib'
mkexe "$n/guest" "$fx/tiny_main.c" "$n/libTiny.dylib"
expect_ok executable_path "$decoy_cwd" "$work/executable_path.out" 'D1_OK 44' "$n/guest"

# 14. Strong symbol missing from replacement library; another library still
# exports the same symbol and the importing branch is never taken.
n="$work/neg/missing-export"
mkdir -p "$n"
mkdylib "$fx/one_lib.c" "$n/libOne.dylib" '@loader_path/libOne.dylib'
mkdylib "$fx/two_lib.c" "$n/libTwo.dylib" '@loader_path/libTwo.dylib'
mkexe "$n/guest" "$fx/missing_sym_main.c" "$n/libOne.dylib" "$n/libTwo.dylib"
mkdylib "$fx/one_lib.c" "$n/libOne-reduced.dylib" '@loader_path/libOne.dylib' -DREDUCED
mv -f "$n/libOne-reduced.dylib" "$n/libOne.dylib"
expect_reject missing_export "$work/run-cwd" "$work/missing_export.out" \
    'missing import: @loader_path/libOne.dylib _only_one' "$n/guest"

# 15. A library initializer can call the host before main. Keep a second copy
# with header-relative offsets for the malformed table tests below.
n="$work/neg/initializer"
mkdir -p "$n"
mkdylib "$fx/ctor_lib.c" "$n/libTiny.dylib" '@loader_path/libTiny.dylib'
mkexe "$n/guest" "$fx/neg_main.c" "$n/libTiny.dylib"
expect_ok initializer "$work/run-cwd" "$work/initializer.out" $'CTOR_RAN\nMAIN_RAN' "$n/guest"
mkdylib "$fx/ctor_lib.c" "$n/offsets.dylib" '@loader_path/libTiny.dylib' -Wl,-init_offsets
cp "$n/offsets.dylib" "$n/libTiny.dylib"
expect_ok init_offsets "$work/run-cwd" "$work/offsets.out" $'CTOR_RAN\nMAIN_RAN' "$n/guest"

# Even a valid first library must remain silent if a later library or the root fails.
mkdylib "$fx/ctor_lib.c" "$n/libLate.dylib" '@loader_path/libLate.dylib'
mkexe "$n/late" "$fx/neg_main.c" "$n/libTiny.dylib" -Wl,-needed_library,"$n/libLate.dylib"
mkexe "$n/root" "$fx/neg_main.c" "$fx/ctor_lib.c" -Wl,-init_offsets,-needed_library,"$n/libTiny.dylib"

# Both branches mutate C's initialized data. Check table order, shared identity,
# sibling order, and a mix of offsets and rebased pointers in the same graph.
n="$work/init-order"
mkdir -p "$n"
mkdylib "$fx/init_order.c" "$n/libC.dylib" '@loader_path/libC.dylib' -DSHARED
for branch in A B; do
    mkdylib "$fx/init_order.c" "$n/lib$branch.dylib" "@loader_path/lib$branch.dylib" \
        "-DBRANCH=\"$branch\"" "$n/libC.dylib"
done
mkexe "$n/ab" "$fx/init_order.c" "$n/libA.dylib" "$n/libB.dylib"
mkexe "$n/ba" "$fx/init_order.c" "$n/libB.dylib" "$n/libA.dylib"
expect_ok init_ab "$n" "$n/ab.out" $'C1\nC2\nA 13\nB 14\nROOT\nMAIN' ./ab
expect_ok init_ba "$n" "$n/ba.out" $'C1\nC2\nB 13\nA 14\nROOT\nMAIN' ./ba
mkdylib "$fx/init_order.c" "$n/libC.dylib" '@loader_path/libC.dylib' -DSHARED -Wl,-init_offsets
expect_ok init_mixed "$n" "$n/mixed.out" $'C1\nC2\nA 13\nB 14\nROOT\nMAIN' ./ab
mkexe "$n/weak" "$fx/init_order.c" -Wl,-weak_library,"$n/libA.dylib" "$n/libB.dylib"
rm "$n/libA.dylib"
expect_ok init_weak_absent "$n" "$n/weak.out" $'C1\nC2\nB 13\nROOT\nMAIN' ./weak

# Pass a controlled environment and the original relative spelling of argv[0].
mkdylib "$fx/init_abi_lib.c" "$n/libAbi.dylib" '@loader_path/libAbi.dylib'
ln -s abi "$n/launch"
for format in pointers offsets; do
    flags=()
    if [[ $format == offsets ]]; then flags=(-Wl,-init_offsets); fi
    mkexe "$n/abi" -Wl,-e,_abi_main "$fx/init_abi_main.c" "$n/libAbi.dylib" "${flags[@]}"
    last_rc=0
    ( cd "$n" && exec timeout 10 env -i INIT_TEST='来宾 参数' "$runner" ./launch '文档 #1' 'two words' ) \
        </dev/null >"$n/abi.out" 2>&1 || last_rc=$?
    check_output "init_abi_$format" "$n/abi.out" 37 'INIT_ABI_OK'
done

# 16-18. Main -> Mid -> Leaf. A missing Leaf cannot be supplied by cwd.
n="$work/chain"
mkdir -p "$n"
mkdylib "$fx/leaf_lib.c" "$n/libLeaf.dylib" '@loader_path/libLeaf.dylib'
mkdylib "$fx/mid_lib.c" "$n/libMid.dylib" '@loader_path/libMid.dylib' "$n/libLeaf.dylib"
mkexe "$n/guest" "$fx/mid_main.c" "$n/libMid.dylib"
expect_ok chain_call "$work/run-cwd" "$work/chain.out" 'MAIN_RAN' "$n/guest"
mv "$n/libLeaf.dylib" "$work/run-cwd/"
expect_reject chain_missing_leaf "$work/run-cwd" "$work/chain_missing_leaf.out" \
    'missing library: @loader_path/libLeaf.dylib required by @loader_path/libMid.dylib' "$n/guest"

# Force a back edge even though Leaf does not import any symbols from Mid.
mkdylib "$fx/leaf_lib.c" "$n/libLeaf.dylib" '@loader_path/libLeaf.dylib' \
    -Xlinker -needed_library -Xlinker "$n/libMid.dylib"
expect_ok chain_cycle "$work/run-cwd" "$work/chain_cycle.out" 'MAIN_RAN' "$n/guest"

# 19-20. Mid's missing weak library must not shift Leaf's ordinal.
mv "$work/run-cwd/libLeaf.dylib" "$n/"
mkdylib "$fx/weak_mid.c" "$n/libMid.dylib" '@loader_path/libMid.dylib' \
    -Xlinker -weak_library -Xlinker "$work/template/libTiny.dylib" "$n/libLeaf.dylib"
expect_ok weak_transitive_absent "$work/run-cwd" "$work/weak_transitive_absent.out" 'MAIN_RAN' "$n/guest"
ln -s "$work/template/libTiny.dylib" "$n/libTiny.dylib"
expect_reject weak_transitive_symlink "$work/run-cwd" "$work/weak_transitive_symlink.out" \
    'invalid library path: @loader_path/libTiny.dylib' "$n/guest"

# 21. Main links only A and B. Both must see the same address and value in C.
n="$work/diamond"
mkdir -p "$n"
mkdylib "$fx/diamond_c.c" "$n/libDiamondC.dylib" '@loader_path/libDiamondC.dylib'
mkdylib "$fx/diamond_a.c" "$n/libDiamondA.dylib" '@loader_path/libDiamondA.dylib' "$n/libDiamondC.dylib"
mkdylib "$fx/diamond_b.c" "$n/libDiamondB.dylib" '@loader_path/libDiamondB.dylib' "$n/libDiamondC.dylib"
mkexe "$n/guest" "$fx/diamond_main.c" "$n/libDiamondA.dylib" "$n/libDiamondB.dylib"
expect_ok diamond "$work/run-cwd" "$work/diamond.out" 'DIAMOND_OK 11 29' "$n/guest"

# 22-24. A weak dependency retains its ordinal even when absent. A bad file is not absent.
n="$work/weak"
mkdir -p "$n"
cp "$work/template/libTiny.dylib" "$ddir/libAlpha.dylib" "$n/"
mkexe "$n/guest" "$fx/weak_main.c" -Xlinker -weak_library -Xlinker "$n/libTiny.dylib" "$n/libAlpha.dylib"
expect_ok weak_present "$decoy_cwd" "$work/present.out" 'MAIN_RAN weak 7 11' "$n/guest"
mv "$n/libTiny.dylib" "$n/away.dylib"
expect_ok weak_absent "$decoy_cwd" "$work/absent.out" 'MAIN_RAN weak -1 11' "$n/guest"
cp "$work/wrong_id.dylib" "$n/libTiny.dylib"
expect_reject weak_invalid "$decoy_cwd" "$work/invalid.out" 'invalid dylib ID' "$n/guest"

# D6: the first weak definition wins until a strong definition appears.
n="$work/coalesce"
mkdir -p "$n"
src="$fx/coalesce.c"
a="$n/libA.dylib"
b="$n/libB.dylib"
mkdylib "$src" "$a" '@loader_path/libA.dylib' -DPROBE=probe_a -DVALUE=10
mkdylib "$src" "$b" '@loader_path/libB.dylib' -DPROBE=probe_b -DVALUE=20
mkexe "$n/ab" "$src" "$a" "$b"
mkexe "$n/ba" "$src" "$b" "$a"
mkexe "$n/weak" "$src" -DVALUE=30 "$a" "$b"
mkexe "$n/strong" "$src" -DVALUE=40 -DSTRONG "$a" "$b"
mkexe "$n/optional" "$src" -DABSENT -Wl,-weak_library,"$a"
mkdylib "$src" "$n/strong-b" '@loader_path/libB.dylib' -DPROBE=probe_b -DVALUE=50 -DSTRONG
mkdylib "$src" "$n/reduced-a" '@loader_path/libA.dylib' -DPROBE=probe_a -DVALUE=10 -DSTRONG \
    -Wl,-exported_symbol,_probe_a

check_coalesced() { # case exe expected-winner
    local v=$3 expected
    printf -v expected 'CTOR_RAN %d %d %d\nCTOR_RAN %d %d %d\nMAIN_RAN %d %d %d' \
        "$v" "$v" "$((v+1))" "$v" "$v" "$((v+2))" "$v" "$v" "$((v+3))"
    expect_ok "coalesce_$1" "$n" "$n/$1.out" "$expected" "./$2"
}
check_coalesced ab ab 10
check_coalesced ba ba 20
check_coalesced root_weak weak 30
check_coalesced root_strong strong 40
mv "$b" "$n/weak-b"
cp "$n/strong-b" "$b"
check_coalesced late_strong ab 50
check_coalesced strong_over_root weak 50
mv "$a" "$n/weak-a"
expect_ok coalesce_absent "$n" "$n/absent.out" 'MAIN_RAN absent' ./optional
# The import still requires A's export, even though B has a strong definition.
cp "$n/reduced-a" "$a"
expect_reject coalesce_missing "$n" "$n/missing.out" 'missing import: @loader_path/libA.dylib ' ./ab
mv "$n/weak-a" "$a"
mv "$n/weak-b" "$b"

# 25. Even an uncalled library function must have its lazy host imports resolved.
n="$work/neg/host-import"
setup_tiny_dir "$n"
mkdylib "$fx/tiny_math.c" "$n/libTiny.dylib" '@loader_path/libTiny.dylib' -DMISSING_IMPORT
expect_reject host_import "$work/run-cwd" "$work/host.out" \
    'missing import: /usr/lib/libSystem.B.dylib _optional' "$n/guest"

# 26-28. Synthesize load-command combinations the linker normally avoids.
n="$work/duplicate"
mkdir -p "$n" "$work/neg/weak-strong"
cp "$work/template/libTiny.dylib" "$n/"
mkdylib "$fx/tiny_math.c" "$n/libCopy.dylib" '@loader_path/libCopy.dylib' -Wl,-exported_symbol,_plus
mkexe "$n/guest" "$fx/tiny_main.c" "$n/libCopy.dylib" "$n/libTiny.dylib"
setup_tiny_dir "$work/neg/unmapped"
mkexe "$n/padding" "$fx/neg_main.c" "$n/libTiny.dylib" -Wl,-rpath,@loader_path
python3 - "$work" <<'PY'
from pathlib import Path
import struct
import sys

work = Path(sys.argv[1])

def commands(data):
    offset = 32
    for _ in range(struct.unpack_from('<I', data, 16)[0]):
        cmd, size = struct.unpack_from('<II', data, offset)
        yield cmd, offset
        offset += size

def initializer(data, kind):
    for cmd, segment in commands(data):
        if cmd == 0x19:  # LC_SEGMENT_64
            for i in range(struct.unpack_from('<I', data, segment + 64)[0]):
                section = segment + 72 + 80 * i
                if data[section + 64] == kind:
                    return section, struct.unpack_from('<I', data, section + 48)[0]
    raise AssertionError('missing initializer section')

# D6: change only metadata, never any code. Invalid later
# bindings must prevent even the first library's constructor from running.
co = work / 'coalesce'
for source, old, new, dest in [
        ('strong', b'H_pick\0', b'H_lost\0', 'bad_marker'),
        ('ab', b'@_pick\0', b'@_lost\0', 'bad_pair'),
        ('libB.dylib', b'@_pick\0', b'@_lost\0', 'bad_local'),
        ('libB.dylib', b'@_pick\0', b'B_pick\0', 'bad_flags'),
        ('libB.dylib', b'@_pick\0Q', b'@_pick\0R', 'bad_type')]:
    data = bytearray((co / source).read_bytes())
    info = next(pos for cmd, pos in commands(data) if cmd == 0x80000022)
    start, size = struct.unpack_from('<II', data, info + 24)
    pos = data.index(old, start, start + size)
    data[pos:pos + len(old)] = new
    (co / dest).write_bytes(data)

# The executable's first weak slot is in __DATA_CONST, normally writable until seal().
data = bytearray((co / 'ab').read_bytes())
seg = next(pos for cmd, pos in commands(data) if cmd == 0x19 and
           data.startswith(b'__DATA_CONST\0', pos + 8))
struct.pack_into('<I', data, seg + 60, 1)  # initprot = VM_PROT_READ
(co / 'bad_readonly').write_bytes(data)

# Both weak exports have a three-byte terminal (flags and a two-byte offset).
data = bytearray((co / 'libB.dylib').read_bytes())
info = next(pos for cmd, pos in commands(data) if cmd == 0x80000022)
start, size = struct.unpack_from('<II', data, info + 40)
pos = data.index(b'\x03\x04', start, start + size)
data[pos + 1] |= 0x40
(co / 'bad_export').write_bytes(data)

# Only the metadata or initializer value changes, never the code.
init = work / 'neg/initializer'
data = (init / 'offsets.dylib').read_bytes()
section, slot = initializer(data, 0x16)  # S_INIT_FUNC_OFFSETS
for name, pos, fmt, value in [
        ('offset_header', slot, 'I', 0),
        ('offset_outside', slot, 'I', 0xffffffff),
        ('offset_size', section + 40, 'Q', 3),
        ('offset_file', section + 32, 'Q', struct.unpack_from('<Q', data, section + 32)[0] + 4),
        ('term', section + 64, 'I', 0x0a),
        ('tls', section + 64, 'I', 0x15)]:
    bad = bytearray(data)
    struct.pack_into('<' + fmt, bad, pos, value)
    (init / name).write_bytes(bad)

# C's first initializer is valid. The second points into executable __TEXT
# but not __text; rejection must happen before even the first line (C1).
shared = work / 'init-order/libC.dylib'
data = shared.read_bytes()
section, slot = initializer(data, 0x16)
assert struct.unpack_from('<Q', data, section + 40)[0] == 8
bad = bytearray(data)
struct.pack_into('<I', bad, slot + 4, slot)
shared.write_bytes(bad)
# Keep a complete entry inside the original file range but misalign it.
bad = bytearray(data)
addr = struct.unpack_from('<Q', data, section + 32)[0]
struct.pack_into('<QQI', bad, section + 32, addr + 1, 4, slot + 1)
(shared.parent / 'unaligned').write_bytes(bad)

data = (init / 'libLate.dylib').read_bytes()
section, slot = initializer(data, 0x09)  # S_MOD_INIT_FUNC_POINTERS
# Point at the table itself (mapped, rebased, but not executable).
for name, pos, value in [('pointer_data', slot, struct.unpack_from('<Q', data, section + 32)[0]),
                         ('pointer_null', slot, 0), ('pointer_size', section + 40, 7)]:
    bad = bytearray(data)
    struct.pack_into('<Q', bad, pos, value)
    (init / name).write_bytes(bad)

bad = bytearray((init / 'root').read_bytes())
_, slot = initializer(bad, 0x16)
struct.pack_into('<I', bad, slot, 0xffffffff)
(init / 'root').write_bytes(bad)

# Bind _plus and _delta via different ordinals for the same install name.
exe = work / 'duplicate/guest'
data = exe.read_bytes()
assert data.count(b'@loader_path/libCopy.dylib') == 1
exe.write_bytes(data.replace(b'@loader_path/libCopy.dylib', b'@loader_path/libTiny.dylib'))

# Change only the load kind, leaving the strong import flags intact.
data = bytearray((work / 'template/negative').read_bytes())
for cmd, offset in commands(data):
    if cmd == 0xc and data.startswith(b'@loader_path/libTiny.dylib', offset + 24):
        struct.pack_into('<I', data, offset, 0x80000018)  # LC_LOAD_WEAK_DYLIB
        (work / 'neg/weak-strong/guest').write_bytes(data)

# LC_RPATH may not hide bytes after the first NUL.
exe = work / 'duplicate/padding'
data = bytearray(exe.read_bytes())
for cmd, offset in commands(data):
    if cmd == 0x8000001c:  # LC_RPATH
        end = offset + struct.unpack_from('<I', data, offset + 4)[0]
        assert data[end - 2:end] == b'\0\0'
        data[end - 1] = 1
        exe.write_bytes(data)

# _delta is within the image span, but the segment is not mapped.
lib = work / 'neg/unmapped/libTiny.dylib'
data = bytearray(lib.read_bytes())
for cmd, offset in commands(data):
    if cmd == 0x19 and data.startswith(b'__DATA\0', offset + 8):
        struct.pack_into('<I', data, offset + 60, 0)  # initprot
        lib.write_bytes(data)
PY
expect_ok duplicate "$work/run-cwd" "$work/duplicate.out" 'D1_OK 44' "$n/guest"
expect_reject weak_strong "$decoy_cwd" "$work/weak-strong.out" \
    'missing import: @loader_path/libTiny.dylib _delta' "$work/neg/weak-strong/guest"
expect_reject unmapped_export "$work/run-cwd" "$work/unmapped.out" \
    'export outside mapped segments: @loader_path/libTiny.dylib _delta' "$work/neg/unmapped/guest"

expect_reject rpath_padding "$decoy_cwd" "$work/padding.out" 'invalid rpath' "$n/padding"

co="$work/coalesce"
expect_reject coalesce_marker "$co" "$co/marker.out" 'invalid strong definition marker: _lost' ./bad_marker
expect_reject coalesce_pair "$co" "$co/pair.out" 'conflicting weak binding: _pick' ./bad_pair
expect_reject coalesce_readonly "$co" "$co/readonly.out" 'fixup outside writable data' ./bad_readonly
for bad in local flags type export; do
    case $bad in
        local) reason='missing local weak definition: _lost' ;;
        flags|type) reason='unsupported weak binding: _pick' ;;
        export) reason='@loader_path/libB.dylib: unsupported export flags' ;;
    esac
    cp "$co/bad_$bad" "$co/libB.dylib"
    expect_reject "coalesce_$bad" "$co" "$co/$bad.out" "$reason" ./ab
done

order="$work/init-order"
expect_reject init_second_target "$order" "$order/second.out" 'invalid initializer target' ./weak
cp "$order/unaligned" "$order/libC.dylib"
expect_reject init_unaligned "$order" "$order/unaligned.out" 'invalid initializer section' ./weak

init="$work/neg/initializer"
expect_reject init_bad_root "$work/run-cwd" "$init/root.out" 'invalid initializer target' "$init/root"
for bad in pointer_data pointer_null pointer_size; do
    reason='invalid initializer target'
    if [[ $bad == pointer_size ]]; then reason='invalid initializer section'; fi
    cp "$init/$bad" "$init/libLate.dylib"
    expect_reject "init_$bad" "$work/run-cwd" "$init/$bad.out" "$reason" "$init/late"
done
mkdylib "$fx/tiny_math.c" "$init/libLate.dylib" '@loader_path/libLate.dylib' -DMISSING_IMPORT
expect_reject init_late_import "$work/run-cwd" "$init/import.out" \
    'missing import: /usr/lib/libSystem.B.dylib _optional' "$init/late"
# D9 expectation updates (with positive coverage and additional negative fixtures):
# - A legal S_MOD_TERM_FUNC_POINTERS section is no longer rejected by type alone; here the
#   4-byte-aligned S_INIT_FUNC_OFFSETS section fails 8-byte terminator section alignment.
# - S_THREAD_LOCAL_INIT_FUNCTION_POINTERS (0x15) remains explicitly unsupported per D9.2 item 4.
for bad in offset_header offset_outside offset_size offset_file term tls; do
    case $bad in
        offset_header|offset_outside) reason='invalid initializer target' ;;
        offset_size|offset_file) reason='invalid initializer section' ;;
        term) reason='invalid terminator section' ;;
        tls) reason='thread-local initializer callbacks are unsupported' ;;
    esac
    cp "$init/$bad" "$init/libTiny.dylib"
    expect_reject "init_$bad" "$work/run-cwd" "$init/$bad.out" "$reason" "$init/guest"
done

# A second spelling of an already loaded file still has to match its LC_ID_DYLIB.
mkexe "$n/alias" "$fx/neg_main.c" "$n/libTiny.dylib" \
    -Xlinker -needed_library -Xlinker "$work/neg/exec-prefix/libTiny.dylib"
expect_reject alias_id "$work/run-cwd" "$work/alias.out" \
    'invalid dylib ID: @loader_path/libTiny.dylib, expected @executable_path/libTiny.dylib' "$n/alias"

# Weak @rpath imports keep their ordinal. Only absence permits trying another directory.
n="$work/Weak.app/Contents/MacOS"
f="$work/Weak.app/Contents/Frameworks"
mkdir -p "$n" "$f"
cp "$ddir/libAlpha.dylib" "$n/"
cp "$work/neg/rpath-prefix/libTiny.dylib" "$f/"
mkexe "$n/guest" "$fx/weak_main.c" -Xlinker -weak_library -Xlinker "$f/libTiny.dylib" \
    "$n/libAlpha.dylib" -Wl,-rpath,@loader_path,-rpath,@executable_path/../Frameworks
expect_ok rpath_weak_present "$decoy_cwd" "$work/wp.out" 'MAIN_RAN weak 7 11' "$n/guest"
cp "$work/wrong_id.dylib" "$n/libTiny.dylib"
expect_reject rpath_weak_bad_first "$decoy_cwd" "$work/wb.out" 'invalid dylib ID' "$n/guest"
ln -sf "$f/libTiny.dylib" "$n/libTiny.dylib"
expect_reject rpath_weak_symlink "$decoy_cwd" "$work/ws.out" 'invalid library path: @rpath/libTiny.dylib' "$n/guest"
rm "$n/libTiny.dylib" "$f/libTiny.dylib"
expect_ok rpath_weak_absent "$decoy_cwd" "$work/wa.out" 'MAIN_RAN weak -1 11' "$n/guest"

# Reject a host search path even if an earlier entry would have resolved the library.
n="$work/neg/rpath-prefix"
mkexe "$n/absolute" "$fx/neg_main.c" "$n/libTiny.dylib" -Wl,-rpath,@loader_path,-rpath,/usr/lib
expect_reject rpath_absolute "$decoy_cwd" "$work/absolute.out" 'invalid rpath: /usr/lib' "$n/absolute"

# Run the same bundle through the real path and a relative link outside it.
bundle() {
    n="$work/$1.app/Contents/MacOS"
    f="$work/$1.app/Contents/Frameworks"
    mkdir -p "$n" "$f"
}

bundle '演示 App'
ln -s '../演示 App.app/Contents/MacOS/guest' "$work/run-cwd/launch"
for token in executable loader; do
    mkdylib "$fx/tiny_math.c" "$f/libTiny.dylib" "@${token}_path/../Frameworks/libTiny.dylib"
    mkexe "$n/guest" "$fx/tiny_main.c" "$f/libTiny.dylib"
    expect_ok "bundle_${token}_frameworks" "$decoy_cwd" "$work/direct.out" 'D1_OK 44' "$n/guest"
    expect_ok "bundle_${token}_relsym" "$work/run-cwd" "$work/link.out" 'D1_OK 44' ./launch
done

# The bridge loads Leaf beside itself and Tiny beside the executable.
cp "$work/neg/exec-prefix/libTiny.dylib" "$n/"
mkdylib "$fx/leaf_lib.c" "$f/libLeaf.dylib" '@loader_path/libLeaf.dylib'
mkdylib "$fx/mid_lib.c" "$f/libBridge.dylib" '@loader_path/../Frameworks/libBridge.dylib' \
    "$f/libLeaf.dylib" -Xlinker -needed_library -Xlinker "$n/libTiny.dylib"
mkexe "$n/bridge" "$fx/mid_main.c" "$f/libBridge.dylib"
expect_ok bundle_library_two_dirs "$decoy_cwd" "$work/bridge.out" 'MAIN_RAN' "$n/bridge"
mv "$work/演示 App.app" "$work/not-a-bundle"
expect_reject bundle_layout "$decoy_cwd" "$work/layout.out" \
    'invalid library path: @loader_path/../Frameworks/libTiny.dylib' "$work/not-a-bundle/Contents/MacOS/guest"

# Search in declaration order, not link-time order or cwd. Fall back only on absence.
bundle Search
cp "$work/neg/rpath-prefix/libTiny.dylib" "$n/"
mkdylib "$fx/tiny_math.c" "$f/libTiny.dylib" '@rpath/libTiny.dylib' -DTINY_DECOY
mkexe "$n/guest" "$fx/tiny_main.c" "$f/libTiny.dylib" \
    -Wl,-rpath,@executable_path,-rpath,@executable_path/../Frameworks
expect_ok rpath_order "$decoy_cwd" "$work/order.out" 'D1_OK 44' "$n/guest"
mv -f "$n/libTiny.dylib" "$f/"
expect_ok rpath_missing_fallback "$decoy_cwd" "$work/fallback.out" 'D1_OK 44' "$n/guest"
mv "$f" "$work/external"
ln -s "$work/external" "$f"
expect_reject identity_dir_symlink "$decoy_cwd" "$work/dirlink.out" \
    'invalid library path: @rpath/libTiny.dylib' "$n/guest"

# Inherited @loader_path is anchored at the declaring image. A local LC_RPATH wins.
bundle Chain
printf 'int leaf_fn(void) { return 99; }\n' > "$work/decoy_leaf.c"
mkdylib "$fx/leaf_lib.c" "$n/libLeaf.dylib" '@rpath/libLeaf.dylib'
mkdylib "$work/decoy_leaf.c" "$f/libLeaf.dylib" '@rpath/libLeaf.dylib'
mkdylib "$fx/mid_lib.c" "$f/libMid.dylib" '@rpath/libMid.dylib' "$n/libLeaf.dylib"
mkexe "$n/guest" "$fx/mid_main.c" "$f/libMid.dylib" -Wl,-rpath,@loader_path,-rpath,@loader_path/../Frameworks
expect_ok rpath_transitive_inherit "$decoy_cwd" "$work/inherit.out" 'MAIN_RAN' "$n/guest"
mv "$f/libLeaf.dylib" "$work/decoy.dylib"
mv "$n/libLeaf.dylib" "$f/"
mv "$work/decoy.dylib" "$n/libLeaf.dylib"
mkdylib "$fx/mid_lib.c" "$f/libMid.dylib" '@rpath/libMid.dylib' "$f/libLeaf.dylib" -Wl,-rpath,@loader_path
expect_ok rpath_local_scope "$decoy_cwd" "$work/local.out" 'MAIN_RAN' "$n/guest"
mkdylib "$fx/leaf_lib.c" "$f/libLeaf.dylib" '@rpath/libLeaf.dylib' \
    -Xlinker -needed_library -Xlinker "$f/libMid.dylib"
expect_ok rpath_cycle "$decoy_cwd" "$work/rcycle.out" 'MAIN_RAN' "$n/guest"

# Same install name, distinct files. Replacing the second copy by a hard link must share C.
bundle Identity
mkdylib "$fx/diamond_c.c" "$n/libC.dylib" '@loader_path/libC.dylib'
cp "$n/libC.dylib" "$f/"
mkdylib "$fx/diamond_a.c" "$n/libA.dylib" '@loader_path/libA.dylib' "$n/libC.dylib"
mkdylib "$fx/diamond_b.c" "$f/libB.dylib" '@executable_path/../Frameworks/libB.dylib' "$f/libC.dylib"
mkexe "$n/distinct" "$fx/diamond_main.c" -DDISTINCT "$n/libA.dylib" "$f/libB.dylib"
mkexe "$n/shared" "$fx/diamond_main.c" "$n/libA.dylib" "$f/libB.dylib"
expect_ok identity_loader_not_merged "$decoy_cwd" "$work/distinct.out" 'DISTINCT_OK 29 11' "$n/distinct"
ln -f "$n/libC.dylib" "$f/libC.dylib"
expect_ok identity_hardlink "$decoy_cwd" "$work/hardlink.out" 'DIAMOND_OK 11 29' "$n/shared"

# A's @rpath must not leak to B, even after C was found and loaded through A.
bundle Branches
mkdylib "$fx/diamond_c.c" "$n/libC.dylib" '@rpath/libC.dylib'
mkdylib "$fx/diamond_a.c" "$n/libA.dylib" '@loader_path/libA.dylib' "$n/libC.dylib" -Wl,-rpath,@loader_path
mkdylib "$fx/diamond_b.c" "$f/libB.dylib" '@executable_path/../Frameworks/libB.dylib' "$n/libC.dylib"
mkexe "$n/guest" "$fx/diamond_main.c" "$n/libA.dylib" "$f/libB.dylib"
expect_reject rpath_branch_scope "$decoy_cwd" "$work/branch.out" \
    'missing library: @rpath/libC.dylib required by @executable_path/../Frameworks/libB.dylib' "$n/guest"
mkdylib "$fx/diamond_b.c" "$f/libB.dylib" '@executable_path/../Frameworks/libB.dylib' \
    "$n/libC.dylib" -Wl,-rpath,@executable_path
expect_ok identity_rpath_shared "$decoy_cwd" "$work/shared.out" 'DIAMOND_OK 11 29' "$n/guest"

bundle Outside
mkdylib "$fx/tiny_math.c" "$work/Outside.app/libTiny.dylib" '@executable_path/../../libTiny.dylib'
mkexe "$n/guest" "$fx/neg_main.c" "$work/Outside.app/libTiny.dylib"
expect_reject identity_outside "$decoy_cwd" "$work/outside.out" \
    'invalid library path: @executable_path/../../libTiny.dylib' "$n/guest"
mkdylib "$fx/tiny_math.c" "$f/libTiny.dylib" '@rpath/../Frameworks/libTiny.dylib'
mkexe "$n/traversal" "$fx/neg_main.c" "$f/libTiny.dylib" -Wl,-rpath,@executable_path
expect_reject rpath_traversal "$decoy_cwd" "$work/traversal.out" \
    'invalid library path: @rpath/../Frameworks/libTiny.dylib' "$n/traversal"
mkexe "$n/relative" "$fx/neg_main.c" "$work/neg/rpath-prefix/libTiny.dylib" -Wl,-rpath,relative/rpath
expect_reject identity_bad_rpath "$decoy_cwd" "$work/relative.out" 'invalid rpath: relative/rpath' "$n/relative"

# D7: resolve the physical version before expanding the framework's own run paths.
bundle '版本化 Kit'
kit="$f/Kit.framework"
v="$kit/Versions/A"
mkdir -p "$v/Resources" "$v/Libraries"
ln -s A "$kit/Versions/Current"
ln -s Versions/Current/Kit "$kit/Kit"
ln -s Versions/Current/Resources "$kit/Resources"
rp=-Wl,-rpath,@loader_path/../Frameworks
id='@rpath/Kit.framework/Versions/A/Kit'
alias_id='@rpath/Kit.framework/Kit'
mkdylib "$fx/ctor_lib.c" "$v/Kit" "$id"
mkdylib "$fx/ctor_lib.c" "$work/alias.dylib" "$alias_id"
mkdylib "$fx/ctor_lib.c" "$work/current.dylib" '@rpath/Kit.framework/Versions/Current/Kit'
mkexe "$n/version" "$fx/neg_main.c" "$v/Kit" "$rp"
mkexe "$n/aliases" "$fx/neg_main.c" "$work/alias.dylib" -Wl,-needed_library,"$v/Kit" \
    -Wl,-needed_library,"$work/current.dylib" "$rp"
mkexe "$n/optional" "$fx/init_order.c" -Wl,-weak_library,"$work/alias.dylib" "$rp"
expect_ok framework_version "$decoy_cwd" "$work/version.out" $'CTOR_RAN\nMAIN_RAN' "$n/version"
expect_ok framework_one_init "$decoy_cwd" "$work/aliases.out" $'CTOR_RAN\nMAIN_RAN' "$n/aliases"
expect_ok framework_weak "$decoy_cwd" "$work/optional.out" $'CTOR_RAN\nROOT\nMAIN' "$n/optional"

# Weak edges must not hide unsafe or broken aliases. Even absolute in-tree links fail.
for bad in absolute escape loop dangling; do
    case $bad in
        absolute) target="$v" ;;
        escape) target='../../../../MacOS' ;;
        loop) target=Current ;;
        dangling) target=Missing ;;
    esac
    ln -sfn "$target" "$kit/Versions/Current"
    expect_reject "framework_$bad" "$decoy_cwd" "$work/$bad.out" \
        "invalid library path: $alias_id" "$n/optional"
done
ln -sfn A "$kit/Versions/Current"
ln -sfn Versions/A/Other "$kit/Kit"
expect_reject framework_redirect "$decoy_cwd" "$work/redirect.out" \
    "invalid library path: $alias_id" "$n/aliases"
rm "$kit/Kit"
expect_ok framework_weak_missing "$decoy_cwd" "$work/optional.out" $'ROOT\nMAIN' "$n/optional"
ln -s Versions/A/Kit "$kit/Kit"
expect_ok framework_direct_alias "$decoy_cwd" "$work/direct.out" $'CTOR_RAN\nMAIN_RAN' "$n/aliases"
mkdylib "$fx/ctor_lib.c" "$v/Kit" '@rpath/Kit.framework/Versions/B/Kit'
mkdir "$kit/Versions/B"
ln "$v/Kit" "$kit/Versions/B/Kit"
expect_reject framework_id_version "$decoy_cwd" "$work/id.out" 'invalid dylib ID' "$n/version"
mkdylib "$fx/ctor_lib.c" "$v/Kit" '@executable_path/../Frameworks/Kit.framework/Versions/A/Kit'
expect_reject framework_id_prefix "$decoy_cwd" "$work/prefix.out" 'invalid dylib ID' "$n/version"
mkdylib "$fx/ctor_lib.c" "$work/bad.dylib" '@rpath/Kit.framework/Versions/../Kit'
mkexe "$n/bad" "$fx/neg_main.c" "$work/bad.dylib" "$rp"
expect_reject framework_traversal "$decoy_cwd" "$work/traverse.out" 'invalid library path:' "$n/bad"

# Two branches inherit the main's search directory and use different spellings
# of the same Resources dylib. Its @loader_path belongs to the physical version.
res="$v/Resources/Shared.dylib"
mkdylib "$fx/leaf_lib.c" "$v/Resources/Peer.dylib" '@loader_path/Peer.dylib'
mkdylib "$fx/diamond_c.c" "$res" '@rpath/Kit.framework/Resources/Shared.dylib' \
    -Wl,-rpath,@loader_path/../..,-needed_library,"$v/Resources/Peer.dylib"
mkdylib "$fx/diamond_c.c" "$work/shared.dylib" '@rpath/Kit.framework/Versions/A/Resources/Shared.dylib'
mkdylib "$fx/diamond_a.c" "$v/Kit" "$id" "$res"
mkdylib "$fx/diamond_b.c" "$f/libB.dylib" '@rpath/libB.dylib' "$work/shared.dylib" "$rp"
mkexe "$n/diamond" "$fx/diamond_main.c" "$v/Kit" "$f/libB.dylib" "$rp"
expect_ok framework_resources "$decoy_cwd" "$work/resources.out" 'DIAMOND_OK 11 29' "$n/diamond"
ln -sfn ../../MacOS "$kit/Resources"
expect_reject framework_resources_escape "$decoy_cwd" "$work/res-escape.out" \
    'invalid library path: @rpath/Kit.framework/Resources/Shared.dylib' "$n/diamond"
ln -sfn Versions/Current/Resources "$kit/Resources"
mv "$res" "$work/moved.dylib"
ln -s "$work/moved.dylib" "$res"
expect_reject framework_leaf_link "$decoy_cwd" "$work/res-link.out" 'invalid library path:' "$n/diamond"

# Direct framework reference, no inherited rpath: each explicit upward route
# must reach Frameworks. Local Libraries wins over the later decoy.
bridge='@executable_path/../Frameworks/Kit.framework/Versions/A/Kit'
mkdylib "$fx/leaf_lib.c" "$f/libLeaf.dylib" '@rpath/libLeaf.dylib'
for route in ../../.. ../../../ ../../../../Frameworks; do
    mkdylib "$fx/mid_lib.c" "$v/Kit" "$bridge" "$f/libLeaf.dylib" "-Wl,-rpath,@loader_path/$route"
    mkexe "$n/bridge" "$fx/mid_main.c" "$v/Kit"
    case $route in
        ../../..) label=parent ;;
        ../../../) label=trailing ;;
        *) label=sibling ;;
    esac
    expect_ok "framework_$label" "$decoy_cwd" "$work/bridge.out" 'MAIN_RAN' "$n/bridge"
done
mkdylib "$fx/leaf_lib.c" "$work/empty.dylib" '@loader_path/../../..//libLeaf.dylib'
mkdylib "$fx/mid_lib.c" "$v/Kit" "$bridge" "$work/empty.dylib"
expect_reject framework_empty_part "$decoy_cwd" "$work/empty.out" \
    'invalid library path: @loader_path/../../..//libLeaf.dylib' "$n/bridge"
mv "$f/libLeaf.dylib" "$v/Libraries/"
mkdylib "$work/decoy_leaf.c" "$f/libLeaf.dylib" '@rpath/libLeaf.dylib'
mkdylib "$fx/mid_lib.c" "$v/Kit" "$bridge" "$v/Libraries/libLeaf.dylib" \
    -Wl,-rpath,@loader_path/Frameworks,-rpath,@loader_path/Libraries,-rpath,@loader_path/../../..
expect_ok framework_libraries "$decoy_cwd" "$work/libs.out" 'MAIN_RAN' "$n/bridge"
ln -s Libraries "$v/Frameworks"
expect_reject framework_bad_first "$decoy_cwd" "$work/bad-first.out" \
    'invalid library path: @rpath/libLeaf.dylib' "$n/bridge"
mkdylib "$fx/mid_lib.c" "$v/Kit" "$bridge" "$v/Libraries/libLeaf.dylib" -Wl,-rpath,@loader_path/../../../..
expect_reject framework_bad_rpath "$decoy_cwd" "$work/up.out" 'invalid rpath:' "$n/bridge"
mv "$kit" "$work/relocated.framework"
ln -s "$work/relocated.framework" "$kit"
expect_reject framework_root_link "$decoy_cwd" "$work/root-link.out" 'invalid library path:' "$n/bridge"

# D8: four back edges (B->A, C->A, D->C, D->A). E is discovered after
# the back edges but must initialize before every member of the component.
n="$work/cycle"
mkdir -p "$n"
a="$n/libA.dylib"
b="$n/libB.dylib"
c="$n/libC.dylib"
d="$n/libD.dylib"
e="$n/libE.dylib"
mkdylib "$fx/cycle.c" "$a" '@loader_path/libA.dylib' -DLIB_A -DSTUB
mkdylib "$fx/cycle.c" "$b" '@loader_path/libB.dylib' -DLIB_B "$a"
mkdylib "$fx/init_order.c" "$c" '@loader_path/libC.dylib' '-DBRANCH="C"' "$a"
mkdylib "$fx/init_order.c" "$d" '@loader_path/libD.dylib' '-DBRANCH="D"' -Wl,-needed_library,"$c" "$a"
mkdylib "$fx/init_order.c" "$c" '@loader_path/libC.dylib' '-DBRANCH="C"' "$a" -Wl,-needed_library,"$d"
mkdylib "$fx/ctor_lib.c" "$e" '@loader_path/libE.dylib'
mkdylib "$fx/cycle.c" "$a" '@loader_path/libA.dylib' -DLIB_A "$b" -Wl,-needed_library,"$c",-needed_library,"$e"
mkexe "$n/ab" "$fx/cycle.c" "$a" "$b"
mkexe "$n/ba" "$fx/cycle.c" "$b" "$a"
expect_ok cycle_ab "$n" "$n/ab.out" $'CTOR_RAN\nD 11\nC 12\nB 13\nA 14\nROOT 15\nMAIN 15' ./ab
expect_ok cycle_ba "$n" "$n/ba.out" $'CTOR_RAN\nD 11\nC 12\nA 13\nB 14\nROOT 15\nMAIN 15' ./ba
mv "$e" "$n/away"
expect_reject cycle_late_missing "$n" "$n/late.out" 'missing library: @loader_path/libE.dylib' ./ab
mv "$n/away" "$e"
mkdylib "$fx/cycle.c" "$n/other" '@executable_path/libA.dylib' -DLIB_A -DSTUB
mkdylib "$fx/cycle.c" "$b" '@loader_path/libB.dylib' -DLIB_B "$n/other"
expect_reject cycle_back_id "$n" "$n/id.out" 'invalid dylib ID: @loader_path/libA.dylib' ./ab
mkdylib "$fx/cycle.c" "$b" '@loader_path/libB.dylib' -DLIB_B "$a" -Dvia_b=hidden_b
expect_reject cycle_unbound "$n" "$n/bind.out" 'missing import: @loader_path/libB.dylib _via_b' ./ab

# Bind the executable only to Wrap. Replacing it must not change its ordinals.
n="$work/reexport"
mkdir -p "$n"
wrap="$n/libWrap.dylib"
id='@loader_path/libWrap.dylib'
tiny="$n/libTiny.dylib"
mkdylib "$fx/tiny_math.c" "$wrap" "$id"
mkexe "$n/guest" "$fx/tiny_main.c" "$wrap"
mkdylib "$fx/ctor_lib.c" "$tiny" '@loader_path/libTiny.dylib'
mkdylib "$fx/tiny_math.c" "$n/libBad.dylib" '@loader_path/libBad.dylib' -DTINY_DECOY
mkdylib "$fx/leaf_lib.c" "$wrap" "$id" -Wl,-reexport_library,"$tiny",-reexport_library,"$n/libBad.dylib"
expect_ok reexport_order "$n" "$n/order.out" $'CTOR_RAN\nD1_OK 44' ./guest
mkdylib "$fx/tiny_math.c" "$wrap" "$id" -Wl,-reexport_library,"$n/libBad.dylib"
expect_ok reexport_local "$n" "$n/local.out" 'D1_OK 44' ./guest
mkdylib "$fx/leaf_lib.c" "$wrap" "$id" -Wl,-needed_library,"$tiny"
expect_reject reexport_private "$n" "$n/private.out" 'missing import: @loader_path/libWrap.dylib ' ./guest
mkdylib "$fx/leaf_lib.c" "$wrap" "$id" "$tiny" -Wl,-exported_symbol,_delta
expect_reject reexport_selective "$n" "$n/selective.out" 'missing import: @loader_path/libWrap.dylib _plus' ./guest
# Absent ordinal 1 must not shift either explicit re-export from ordinal 2.
mkdylib "$fx/leaf_lib.c" "$n/libOptional.dylib" '@loader_path/libOptional.dylib'
mkdylib "$fx/leaf_lib.c" "$n/libNext.dylib" '@loader_path/libNext.dylib' \
    -Wl,-weak_library,"$n/libOptional.dylib" "$tiny" -Wl,-exported_symbol,_delta,-exported_symbol,_plus
rm "$n/libOptional.dylib"
mkdylib "$fx/leaf_lib.c" "$wrap" "$id" -Wl,-reexport_library,"$n/libNext.dylib"
expect_ok reexport_transitive "$n" "$n/chain.out" $'CTOR_RAN\nD1_OK 44' ./guest
mv "$tiny" "$n/away"
expect_reject reexport_missing "$n" "$n/missing.out" 'missing library: @loader_path/libTiny.dylib' ./guest
mv "$n/away" "$tiny"

# A whole-library loop must neither hang nor hide the next valid branch.
mkdylib "$fx/leaf_lib.c" "$n/stub" "$id"
mkdylib "$fx/leaf_lib.c" "$n/libLoop.dylib" '@loader_path/libLoop.dylib' -Wl,-reexport_library,"$n/stub"
mkdylib "$fx/leaf_lib.c" "$wrap" "$id" -L"$n" -Wl,-reexport_library,"$n/libLoop.dylib",-reexport_library,"$tiny"
expect_ok reexport_loop_exit "$n" "$n/exit.out" $'CTOR_RAN\nD1_OK 44' ./guest
mkdylib "$fx/leaf_lib.c" "$wrap" "$id" -L"$n" -Wl,-reexport_library,"$n/libLoop.dylib"
expect_reject reexport_loop_missing "$n" "$n/loop.out" 'missing import: @loader_path/libWrap.dylib ' ./guest

# A re-export is not itself a strong definition. Use the actual weak provider.
mkdylib "$fx/coalesce.c" "$wrap" "$id" -DPROBE=probe_a -DVALUE=10
cp "$work/coalesce/strong-b" "$n/libB.dylib"
mkexe "$n/ab" "$fx/coalesce.c" "$wrap" "$n/libB.dylib"
cp "$work/coalesce/libA.dylib" "$n/"
mkdylib "$fx/leaf_lib.c" "$wrap" "$id" -Wl,-reexport_library,"$n/libA.dylib"
check_coalesced reexport ab 50

# ld64.lld cannot alias a dylib symbol, so replace just the padded export trie.
mkdylib "$fx/tiny_math.c" "$n/libSource.dylib" '@loader_path/libSource.dylib' -Dplus=sum -Ddelta=value
mkdylib "$fx/leaf_lib.c" "$n/libLink.dylib" '@loader_path/libLink.dylib'
mkdylib "$fx/leaf_lib.c" "$n/padded" "$id" -Dleaf_fn=reserve_enough_export_trie_space_for_three_forwarding_entries \
    -Wl,-needed_library,"$n/libSource.dylib",-needed_library,"$n/libLink.dylib"
python3 - "$n" <<'PY'
from pathlib import Path
import struct
import sys

n = Path(sys.argv[1])
base = (n / 'padded').read_bytes().replace(b'@loader_path/libLink.dylib', b'@loader_path/libWrap.dylib')
pos = 32
for _ in range(struct.unpack_from('<I', base, 16)[0]):
    cmd, size = struct.unpack_from('<II', base, pos)
    if cmd == 0x80000022:  # LC_DYLD_INFO_ONLY
        start, capacity = struct.unpack_from('<II', base, pos + 40)
    pos += size

def make(file, ordinal=1, target=b'_sum', end=b'\0'):
    # Wrap._plus -> Wrap._next -> Source._sum, Wrap._delta -> Source._value.
    entries = [(b'_plus', 8, 2, b'_next\0'), (b'_delta', 12, 1, b'_value\0'),
               (b'_next', 8, ordinal, target + end)]
    root, nodes = bytearray([0, len(entries)]), bytearray()
    offset = 2 + sum(len(e[0]) + 2 for e in entries)
    for name, flags, index, alias in entries:
        root += name + bytes([0, offset + len(nodes)])
        nodes += bytes([2 + len(alias), flags, index]) + alias + b'\0'
    assert len(root + nodes) <= capacity < 128
    (n / file).write_bytes(base[:start] + (root + nodes).ljust(capacity, b'\0') + base[start + capacity:])

make('libWrap.dylib')
make('zero', 0)
make('range', 99)
make('alias_loop', 2, b'_plus')
make('no_target', 1, b'_absent')
make('unterminated', end=b'')
PY
expect_ok reexport_rename "$n" "$n/rename.out" 'D1_OK 44' ./guest
for bad in zero range alias_loop no_target unterminated; do
    case $bad in
        zero) reason='@loader_path/libWrap.dylib: invalid re-export ordinal' ;;
        range) reason='@loader_path/libWrap.dylib: truncated or malformed object (bad library ordinal' ;;
        unterminated) reason='@loader_path/libWrap.dylib: truncated or malformed object (inconsistent export info size' ;;
        *) reason='unresolved re-export: _next' ;;
    esac
    cp "$n/$bad" "$wrap"
    expect_reject "reexport_$bad" "$n" "$n/$bad.out" "$reason" ./guest
done

# Generate long chains from two small templates; only install names change.
n="$work/budget"
mkdir -p "$n"
mkdylib "$fx/ctor_lib.c" "$n/lib000.dylib" '@loader_path/lib000.dylib'
mkdylib "$fx/leaf_lib.c" "$n/link" '@loader_path/lib001.dylib' -Wl,-needed_library,"$n/lib000.dylib"
mkexe "$n/guest" "$fx/init_order.c" -Wl,-needed_library,"$n/link"
mkexe "$n/weak" "$fx/init_order.c" -Wl,-needed_library,"$n/link",-weak_library,"$n/lib000.dylib"
mkdylib "$fx/ctor_lib.c" "$n/back" '@loader_path/lib000.dylib' -Wl,-needed_library,"$n/link"
python3 - "$n" <<'PY'
from pathlib import Path
import struct
import sys

n = Path(sys.argv[1])
link = (n / 'link').read_bytes()
last = (n / 'lib000.dylib').read_bytes()
back = (n / 'back').read_bytes()
for i in range(1, 130):
    name = f'lib{i:03}.dylib'
    data = link.replace(b'lib001.dylib', name.encode()).replace(b'lib000.dylib', f'lib{i+1:03}.dylib'.encode())
    (n / name).write_bytes(data)
    if i in (65, 128, 129):
        (n / f'end{i}').write_bytes((back if i == 128 else last).replace(b'lib000.dylib', name.encode()))

# Grow only the final virtual span. No large disk files or resident data.
def span(data):
    pos = 32
    for _ in range(struct.unpack_from('<I', data, 16)[0]):
        cmd, size = struct.unpack_from('<II', data, pos)
        if cmd == 0x19:
            addr, length = struct.unpack_from('<QQ', data, pos + 24)
            if data.startswith(b'__TEXT\0', pos + 8):
                base = addr
            if data.startswith(b'__LINKEDIT\0', pos + 8):
                return addr - base, length, pos
        pos += size
    raise AssertionError('expected __LINKEDIT')

root, size, _ = span((n / 'guest').read_bytes())
root_size = (root + size + 4095) & ~4095
data = bytearray(last.replace(b'lib000.dylib', b'lib001.dylib'))
prefix, _, segment = span(data)
struct.pack_into('<I', data, segment + 60, 0)  # leave the unused __LINKEDIT reservation PROT_NONE
for label, total in [('exact', 2**30 - root_size), ('over', 2**30 - root_size + 1), ('single', 2**30 + 1)]:
    struct.pack_into('<Q', data, segment + 32, total - prefix)
    (n / label).write_bytes(data)
PY
mv "$n/lib065.dylib" "$n/save65"
cp "$n/end65" "$n/lib065.dylib"
expect_ok budget_65 "$n" "$n/65.out" $'CTOR_RAN\nROOT\nMAIN' ./guest
expect_ok budget_66_weak "$n" "$n/66.out" $'CTOR_RAN\nCTOR_RAN\nROOT\nMAIN' ./weak
mv "$n/save65" "$n/lib065.dylib"
mv "$n/lib128.dylib" "$n/save128"
cp "$n/end128" "$n/lib128.dylib"
expect_ok budget_128_back_edge "$n" "$n/128.out" $'CTOR_RAN\nROOT\nMAIN' ./guest
mv "$n/save128" "$n/lib128.dylib"
cp "$n/end129" "$n/lib129.dylib"
expect_reject budget_129 "$n" "$n/129.out" 'exceeded 128 dylibs' ./guest
cp "$n/exact" "$n/lib001.dylib"
expect_ok budget_exact "$n" "$n/exact.out" $'CTOR_RAN\nROOT\nMAIN' ./guest
cp "$n/over" "$n/lib001.dylib"
expect_reject budget_over "$n" "$n/over.out" 'exceeded 1 GiB total image size' ./guest
cp "$n/single" "$n/lib001.dylib"
expect_reject budget_single "$n" "$n/single.out" 'image exceeds the 1 GiB limit' ./guest

# Export flag KIND_THREAD_LOCAL (0x01) combined with REEXPORT (0x08) or ABSOLUTE (0x02) kind rejected.
n="$work/export-flags"
mkdir -p "$n"
cp "$work/template/libTiny.dylib" "$n/libTiny.dylib"
mkexe "$n/guest" "$fx/neg_main.c" "$n/libTiny.dylib"
python3 - "$n" <<'PY'
from pathlib import Path
import struct
import sys

n = Path(sys.argv[1])
base = (n / 'libTiny.dylib').read_bytes()
pos = 32
for _ in range(struct.unpack_from('<I', base, 16)[0]):
    cmd, size = struct.unpack_from('<II', base, pos)
    if cmd == 0x80000022:
        start, capacity = struct.unpack_from('<II', base, pos + 40)
    pos += size

def build(name, flags):
    def payload(fl):
        if fl & 8:
            return bytes([fl, 1]) + b'_delta\0'  # reexport: flags, ordinal 1, target name
        return bytes([fl, 0])  # regular definition: flags, address 0
    entries = [(b'_plus', payload(flags)), (b'_delta', payload(0))]
    root, nodes = bytearray([0, len(entries)]), bytearray()
    offset = 2 + sum(len(e[0]) + 2 for e in entries)
    for sym, term in entries:
        root += sym + bytes([0, offset + len(nodes)])
        nodes += bytes([len(term)]) + term + b'\x00'  # terminalSize, payload, childCount=0
    data = base[:start] + (root + nodes).ljust(capacity, b'\0') + base[start + capacity:]
    (n / name).write_bytes(data)

build('tls_reexport', 0x09)
build('absolute_kind', 0x02)
PY
cp "$n/tls_reexport" "$n/libTiny.dylib"
expect_reject export_tls_reexport "$work/run-cwd" "$work/tls_reexp.out" '@loader_path/libTiny.dylib: thread-local re-export flags unsupported for _plus' "$n/guest"
cp "$n/absolute_kind" "$n/libTiny.dylib"
expect_reject export_absolute_kind "$work/run-cwd" "$work/abs_kind.out" '@loader_path/libTiny.dylib: unsupported export flags 0x2 for symbol _plus' "$n/guest"

if [[ $failed -ne 0 ]]; then
    echo "dylib fixtures: $passed passed, $failed failed" >&2
    exit 1
fi
