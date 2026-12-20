#!/usr/bin/env bash
# M4 automated regression entry point.
# Runs the full M0/M1/M2/M3 regression, builds and runs the M4 guest tests
# (login keychain, vImage operations, AppKit gaps, keychain lifecycle), checks
# the loginkeychain LaunchAgent, exercises each M3 app to its sign-in screen,
# probes one "Sign In" click for WebKit/network needs, and tries a local .docx.
set -uo pipefail

ROOT=/home/mf/MSOffice4Linux
export DARLING_SRC=$ROOT/upstream/darling
export DARLING_BUILD=$ROOT/build-m2
export DARLING_ROOT=$ROOT/opt/darling-m2/libexec/darling
export PATH=$ROOT/opt/darling-m2/bin:$ROOT/upstream/third-party/bin:$PATH
export DARLING_ROOTLESS=1
export DARLING_DISABLE_PTRAUTH=1
export GUEST_CC=$ROOT/upstream/darling-skills/darling-guest-testing/scripts/guest-cc.sh
export PKG_CONFIG_PATH=$ROOT/upstream/third-party/pkgconfig
export DISPLAY=:98
export DARLING_APPKIT_BACKEND=x11

LOGS=$ROOT/logs/m4
BIN=$ROOT/tests/bin-m4
PREFIX=$ROOT/dprefix-m4
mkdir -p "$LOGS" "$BIN"
: > "$LOGS/run-summary.tsv"
printf 'test\tstatus\tdetail\n' >> "$LOGS/run-summary.tsv"
FAILS=0

note() {
    printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$LOGS/run-summary.tsv"
    echo "[$1] $2: $3"
    if [ "$2" = FAIL ]; then FAILS=$((FAILS + 1)); fi
}

compile_guest() {
    local name=$1; shift
    "$GUEST_CC" -o "$BIN/$name" "$@" -g > "$LOGS/compile-$name.txt" 2>&1
    local rc=$?
    note "compile_$name" "$([ $rc -eq 0 ] && echo PASS || echo FAIL)" "rc=$rc"
    if [ $rc -ne 0 ]; then tail -15 "$LOGS/compile-$name.txt"; fi
    return 0
}

run_guest_test() {
    local name=$1; shift
    timeout -s KILL 60 darling shell env DPREFIX="$PREFIX" "$@" </dev/null > "$LOGS/run-$name.txt" 2>&1
    local rc=$?
    local verdict=PASS
    if [ $rc -ne 0 ]; then verdict=FAIL; fi
    if grep -q 'fails=' "$LOGS/run-$name.txt"; then
        grep -q 'fails=0' "$LOGS/run-$name.txt" || verdict=FAIL
    fi
    if grep -q 'TEST_FAIL' "$LOGS/run-$name.txt"; then verdict=FAIL; fi
    note "runtime_$name" "$verdict" "rc=$rc"
    tail -6 "$LOGS/run-$name.txt"
}

echo "== M3 regression (M0/M1/M2 + M3 harness, fixes and apps) =="
bash "$ROOT/tests/run_m3.sh" > "$LOGS/m3-regression.txt" 2>&1
m3_rc=$?
m3_fails=$(awk -F'\t' '$2 == "FAIL" {c++} END {print c+0}' "$ROOT/logs/m3/run-summary.tsv" 2>/dev/null)
m3_total=$(awk -F'\t' 'NR > 1 {c++} END {print c+0}' "$ROOT/logs/m3/run-summary.tsv" 2>/dev/null)
note m3_full_regression \
    "$([ $m3_rc -eq 0 ] && [ "${m3_fails:-1}" -eq 0 ] && echo PASS || echo FAIL)" \
    "tests=${m3_total:-0} fails=${m3_fails:-unknown} rc=$m3_rc log=$LOGS/m3-regression.txt"

echo "== build M4 guest tests =="
compile_guest keychain_test "$ROOT/tests/m4/keychain_test.c" -framework Security -framework CoreFoundation -Wl,-sdk_version,10.15
compile_guest vimage_ops_test "$ROOT/tests/m4/vimage_ops_test.c" -framework Accelerate -Wl,-sdk_version,10.15
compile_guest appkit_m4_test "$ROOT/tests/m4/appkit_m4_test.m" -framework AppKit -framework Foundation -Wl,-sdk_version,10.15
compile_guest nsdrawparts_test "$ROOT/tests/m4/nsdrawparts_test.m" -framework AppKit -framework Foundation -fobjc-arc -fblocks -Wl,-sdk_version,10.15

export DPREFIX=$PREFIX
GUEST_BIN=/Volumes/SystemRoot$BIN

echo "== loginkeychain LaunchAgent =="
timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true
rm -f "$PREFIX/Users/$(whoami)/Library/Keychains/login.keychain-db" \
      "$PREFIX/Users/$(whoami)/Library/Keychains/.fl"*
timeout -s KILL 30 darling shell /bin/echo boot-ok </dev/null > "$LOGS/boot-agent.txt" 2>&1
sleep 2
agent_kc=0
[ -s "$PREFIX/Users/$(whoami)/Library/Keychains/login.keychain-db" ] && agent_kc=1
timeout -s KILL 20 darling shell /bin/launchctl list </dev/null > "$LOGS/launchctl-list.txt" 2>&1
agent_listed=0
grep -q 'org.darlinghq.loginkeychain' "$LOGS/launchctl-list.txt" && agent_listed=1
note loginkeychain_agent \
    "$([ $agent_kc -eq 1 ] && [ $agent_listed -eq 1 ] && echo PASS || echo FAIL)" \
    "keychain_created=$agent_kc agent_loaded=$agent_listed"

echo "== M4 guest tests =="
run_guest_test keychain "$GUEST_BIN/keychain_test"
run_guest_test vimage_ops "$GUEST_BIN/vimage_ops_test"
run_guest_test appkit_m4 "$GUEST_BIN/appkit_m4_test"
run_guest_test nsdrawparts "$GUEST_BIN/nsdrawparts_test"

echo "== keychain persistence across container restarts =="
timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true
cat > /tmp/m4_kc_persist.c <<'EOF'
#include <Security/Security.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    CFStringRef svc = CFSTR("org.darlinghq.m4persist.run");
    CFStringRef acct = CFSTR("persisted");
    if (argc >= 2 && strcmp(argv[1], "write") == 0) {
        CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDataRef data = CFDataCreate(NULL, (const UInt8 *)"cross-run", 9);
        CFDictionarySetValue(d, kSecClass, CFSTR("genp"));
        CFDictionarySetValue(d, kSecAttrService, svc);
        CFDictionarySetValue(d, kSecAttrAccount, acct);
        CFDictionarySetValue(d, kSecValueData, data);
        OSStatus st = SecItemAdd(d, NULL);
        printf("write status=%d\n", (int)st);
        CFRelease(data); CFRelease(d);
        return st == errSecSuccess ? 0 : 1;
    }
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(q, kSecClass, CFSTR("genp"));
    CFDictionarySetValue(q, kSecAttrService, svc);
    CFDictionarySetValue(q, kSecAttrAccount, acct);
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef r = NULL;
    OSStatus st = SecItemCopyMatching(q, &r);
    int ok = 0;
    if (st == errSecSuccess && r) {
        CFDataRef dr = (CFDataRef)r;
        ok = CFDataGetLength(dr) == 9 && memcmp(CFDataGetBytePtr(dr), "cross-run", 9) == 0;
        CFRelease(r);
    }
    printf("read status=%d match=%d\n", (int)st, ok);
    CFRelease(q);
    return ok ? 0 : 1;
}
EOF
compile_guest kc_persist /tmp/m4_kc_persist.c -framework Security -framework CoreFoundation -Wl,-sdk_version,10.15
timeout -s KILL 30 darling shell "$GUEST_BIN/kc_persist" write </dev/null > "$LOGS/kc-persist-write.txt" 2>&1
w_rc=$?
timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true
sleep 1
timeout -s KILL 30 darling shell "$GUEST_BIN/kc_persist" read </dev/null > "$LOGS/kc-persist-read.txt" 2>&1
r_rc=$?
note keychain_persistence "$([ $w_rc -eq 0 ] && [ $r_rc -eq 0 ] && echo PASS || echo FAIL)" \
    "write_rc=$w_rc read_rc=$r_rc"

echo "== document opening (local .docx sample) =="
doc_out=$LOGS/doc-open-result.tsv
: > "$doc_out"
M4_DOC_RESULT="$doc_out" bash "$ROOT/tests/m4_doc_open.sh" > "$LOGS/doc-open.txt" 2>&1
doc_verdict=$(awk -F'\t' '$1=="doc_open_word" {print $2}' "$doc_out" 2>/dev/null | tail -1)
doc_detail=$(awk -F'\t' '$1=="doc_open_word" {print $3}' "$doc_out" 2>/dev/null | tail -1)
note doc_open_word "${doc_verdict:-FAIL}" "${doc_detail:-no result}"
timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true

echo "== compress large logs (zstd) =="
if command -v zstd >/dev/null 2>&1; then
    find "$LOGS" -type f -size +1M ! -name '*.zst' -print0 | xargs -0 -r zstd -q -f --rm
fi

echo "== summary =="
cat "$LOGS/run-summary.tsv"
echo "M4_RESULT $([ $FAILS -eq 0 ] && echo PASS || echo FAIL) failures=$FAILS"
exit $([ $FAILS -eq 0 ] && echo 0 || echo 1)
