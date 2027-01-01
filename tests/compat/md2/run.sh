#!/usr/bin/env bash
# Self-contained RFC 1319 MD2 verification: official KAT + independent Python reference cross-check.
set -uo pipefail
fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)
runner=${1:-"$root/build/compat/macho-run"}
if [[ $# -gt 1 || ! -x $runner ]]; then
    echo "usage: $0 [macho-run]" >&2
    exit 2
fi
runner=$(realpath "$runner")

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
ulimit -c 0

python3 - "$work/vectors.h" <<'PYEOF'
import random, re, sys
from pathlib import Path
out = Path(sys.argv[1])
root = Path.cwd()
src = (root / "upstream/darling/src/external/Heimdal/lib/hcrypto/md2.c")
if src.is_file():
    m = re.search(r"static const unsigned char subst\[256\] = \{(.*?)\};", src.read_text(), re.S)
    S = [int(x.strip()) for x in m.group(1).split(",") if x.strip()]
else:
    # Clean checkout without upstream/: S table is a fixed RFC 1319 public constant;
    # read it from the module source under test and verify 7 KAT vectors below anchor it.
    cs = (root / "compat/md2_compat.cpp").read_text()
    m = re.search(r"kS\[256\] = \{(.*?)\};", cs, re.S)
    S = [int(x.strip()) for x in m.group(1).split(",") if x.strip()]
assert len(S) == 256 and sorted(S) == list(range(256))

def md2_py(data: bytes) -> bytes:
    st = bytearray(48)
    C = bytearray(16)
    buf = bytearray()
    def comp(block, chk):
        nonlocal st, C
        if chk:
            l = C[15]
            for i in range(16):
                C[i] ^= S[block[i] ^ l]
                l = C[i]
        for i in range(16):
            st[i+16] = block[i]
            st[i+32] = st[i] ^ block[i]
        t = 0
        for r in range(18):
            for j in range(48):
                st[j] ^= S[t]
                t = st[j]
            t = (t + r) & 0xff
    msg = bytearray(data)
    i = 0
    while i < len(msg):
        chunk = msg[i:i+16]
        buf.extend(chunk)
        if len(buf) == 16:
            comp(bytes(buf), True)
            buf.clear()
        i += 16
    p = 16 - len(buf)
    pad = bytes([p])*p
    update_all = bytes(msg) + pad
    # recompute cleanly from scratch for simplicity:
    st = bytearray(48); C = bytearray(16)
    for off in range(0, len(update_all), 16):
        comp(update_all[off:off+16], True)
    csum = bytes(C)
    comp(csum, False)
    return bytes(st[:16])

kats = [
    ("", "8350e5a3e24c153df2275c9f80692773"),
    ("a", "32ec01ec4a6dac72c0ab96fb34c0b5d1"),
    ("abc", "da853b0d3f88d99b30283a69e6ded6bb"),
    ("message digest", "ab4f496bfb2a530b219ff33031fe06b0"),
    ("abcdefghijklmnopqrstuvwxyz", "4e8ddff3650292ab5a4108c3aa47940b"),
    ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "da33def2a42df13975352846c30338cd"),
    ("12345678901234567890123456789012345678901234567890123456789012345678901234567890", "d5976f79d83d3a0dc9806c3c66f3efd8"),
]
for s, h in kats:
    assert md2_py(s.encode()).hex() == h, f"Python reference disagrees with published KAT for {s!r}"

rng = random.Random(20260101)
vectors = [s.encode() for s, _ in kats]
for n in [0,1,2,15,16,17,31,32,33,47,48,49,63,64,65,127,128,129,255,256,257,511,512,1024,4095,4096]:
    vectors.append(bytes(rng.randrange(256) for _ in range(n)))
for _ in range(350):
    n = rng.randrange(0, 700)
    vectors.append(bytes(rng.randrange(256) for _ in range(n)))

lines = [f"#define NVEC {len(vectors)}",
         "static const unsigned char test_data[] = {" + ",".join(str(b) for b in b"".join(vectors) or b"\0") + "};",
         "static const unsigned long offsets[NVEC+1] = {" + ",".join(str(x) for x in __import__('itertools').accumulate([0]+[len(v) for v in vectors])) + "};",
         "static const unsigned char expected[NVEC][16] = {\n" + ",\n".join("{" + ",".join("0x%02x" % b for b in md2_py(v)) + "}" for v in vectors) + "\n};"]
out.write_text("\n".join(lines) + "\n")
PYEOF

cat > "$work/md2_guest.c" <<'C'
#include <stddef.h>
#include "vectors.h"
extern int printf(const char *, ...);
extern int CC_MD2_Init(void *);
extern int CC_MD2_Update(void *, const void *, unsigned int);
extern int CC_MD2_Final(unsigned char *, void *);
extern unsigned char *CC_MD2(const void *, unsigned int, unsigned char *);

static int hex_diff(const unsigned char *a, const unsigned char *b) {
    for (int i = 0; i < 16; ++i) if (a[i] != b[i]) return 1;
    return 0;
}

int main(void) {
    // Context buffer larger than SDK CC_MD2_CTX (148B) with alignment for side-table safety.
    unsigned long ctx[32];
    // 1. All NVEC vectors one-shot vs independent reference
    for (int i = 0; i < NVEC; ++i) {
        unsigned long len = offsets[i+1] - offsets[i];
        unsigned char out[16];
        for (int j = 0; j < 16; ++j) out[j] = 0xaa;
        if (!CC_MD2(test_data + offsets[i], (unsigned int)len, out)) { printf("oneshot null at %d\n", i); return 1; }
        if (hex_diff(out, expected[i])) { printf("oneshot mismatch at %d len=%lu\n", i, len); return 2; }
    }
    // 2. Streaming irregular chunk sizes (1, 7, 16, 33 bytes) and context reuse across all vectors
    for (int i = 0; i < NVEC; ++i) {
        unsigned long len = offsets[i+1] - offsets[i];
        if (CC_MD2_Init(ctx) != 1) return 3;
        unsigned long pos = 0;
        const unsigned int steps[4] = {1, 7, 16, 33};
        int si = 0;
        while (pos < len) {
            unsigned long chunk = steps[si++ & 3];
            if (chunk > len - pos) chunk = len - pos;
            if (CC_MD2_Update(ctx, test_data + offsets[i] + pos, (unsigned int)chunk) != 1) { printf("update fail\n"); return 4; }
            pos += chunk;
        }
        unsigned char out[16] = {0};
        if (CC_MD2_Final(out, ctx) != 1) return 5;
        if (hex_diff(out, expected[i])) { printf("stream mismatch at %d\n", i); return 6; }
        // Repeated Final after consumption must return 0 and not corrupt output
        unsigned char saved[16];
        for (int j = 0; j < 16; ++j) saved[j] = out[j];
        if (CC_MD2_Final(out, ctx) != 0) { printf("second Final succeeded unexpectedly\n"); return 7; }
        if (hex_diff(out, saved)) return 8;
    }
    // 3. Error/edge inputs
    if (CC_MD2_Init(0) != 0) return 9;
    if (CC_MD2_Update(ctx, test_data, 1) != 0) { /* after Final ctx consumed -> must fail */ printf("update after final accepted\n"); return 10; }
    if (CC_MD2_Final((unsigned char *)0, ctx) != 0) return 11;
    if (CC_MD2(0, 5, (unsigned char *)ctx) != (unsigned char *)0) return 12;
    if (CC_MD2(0, 0, (unsigned char *)ctx) == (unsigned char *)0) return 13; // len 0 with NULL data is valid
    if (hex_diff((unsigned char *)ctx, expected[0])) return 14;
    printf("MD2_GUEST_ALL_OK vectors=%d\n", NVEC);
    return 0;
}
C

cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding)
if ! "${cc[@]}" -I"$work" "$work/md2_guest.c" "$root/tests/compat/libSystem.tbd" -o "$work/md2_guest" >"$work/build.log" 2>&1; then
    cat "$work/build.log" >&2
    echo "FAIL md2_build"
    exit 1
fi
rc=0
( ulimit -c 0; timeout 10 "$runner" "$work/md2_guest" </dev/null > "$work/out" 2>&1 ) || rc=$?
if [[ $rc -ne 0 ]] || ! grep -Fq 'MD2_GUEST_ALL_OK vectors=' "$work/out"; then
    cat "$work/out" >&2
    echo "FAIL md2_kat_stream_edges rc=$rc"
    exit 1
fi
echo "PASS md2_kat_stream_edges"
echo "md2 summary: passed=1 failed=0"
exit 0
