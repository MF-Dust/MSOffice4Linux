#!/usr/bin/env bash
# M2 automated regression entry point.
# Covers M0 runtime regression, M1 Mach-O scan regression, JSC functional test,
# CoreText font enumeration test, three-app static scans, independent three-app
# launch tests, window detection, timeout/abnormal exit logging and M1/M2 diff.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export DARLING_SRC=$ROOT/upstream/darling
export DARLING_BUILD=$ROOT/build-m2
export DARLING_ROOT=$ROOT/opt/darling-m2/libexec/darling
export PATH=$ROOT/opt/darling-m2/bin:$ROOT/upstream/third-party/bin:$PATH
export DARLING_ROOTLESS=1
export DARLING_DISABLE_PTRAUTH=1
export GUEST_CC=$ROOT/upstream/darling-skills/darling-guest-testing/scripts/guest-cc.sh
export PKG_CONFIG_PATH=$ROOT/upstream/third-party/pkgconfig

LOGS=$ROOT/logs/m2
BIN=$ROOT/tests/bin-m2
mkdir -p "$BIN" "$LOGS"
: > "$LOGS/run-summary.tsv"
printf 'test\tstatus\tdetail\n' >> "$LOGS/run-summary.tsv"

note() {
    printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$LOGS/run-summary.tsv"
    echo "[$1] $2: $3"
}

# Xvfb on a private display for GUI regression/launch tests
Xvfb :98 -screen 0 1280x800x24 -nolisten tcp > "$LOGS/98-xvfb.txt" 2>&1 &
XVFB_PID=$!
sleep 1
trap 'kill $XVFB_PID 2>/dev/null || true' EXIT

compile_guest() {
    local name=$1; shift
    "$GUEST_CC" -o "$BIN/$name" "$@" > "$LOGS/compile-$name.txt" 2>&1
    local rc=$?
    note "compile_$name" "$([ $rc -eq 0 ] && echo PASS || echo FAIL)" "rc=$rc"
    if [ $rc -ne 0 ]; then tail -15 "$LOGS/compile-$name.txt"; fi
    return $rc
}

run_guest_test() {
    local name=$1; shift
    local prefix=${DPREFIX_OVERRIDE:-$ROOT/dprefix-m2}
    timeout -s KILL 60 darling shell env DPREFIX="$prefix" "$@" </dev/null > "$LOGS/run-$name.txt" 2>&1
    local rc=$?
    local verdict=PASS
    if [ $rc -ne 0 ]; then verdict=FAIL; fi
    # verify explicit OK marker for tests that emit one
    if grep -q 'fails=' "$LOGS/run-$name.txt"; then
        if ! grep -q 'fails=0' "$LOGS/run-$name.txt"; then verdict=FAIL; fi
    fi
    if grep -q 'TEST_FAIL' "$LOGS/run-$name.txt"; then verdict=FAIL; fi
    note "runtime_$name" "$verdict" "rc=$rc"
    tail -8 "$LOGS/run-$name.txt"
    return $rc
}

app_launch() {
    local key=$1 appdir=$2 appname=$3 exename=$4
    local prefix=$ROOT/dprefix-m2-$key
    export DPREFIX=$prefix
    timeout -s KILL 20 darling shutdown > "$LOGS/launch-$key-shutdown-pre.txt" 2>&1 || true
    if [ ! -f "$prefix/.darling-prefix" ]; then
        timeout -s KILL 60 darling prefix create "$prefix" > "$LOGS/launch-$key-prefix.txt" 2>&1
        note "prefix_$key" "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "$prefix"
    fi
    mkdir -p "$prefix/Applications" "$prefix/Library/PrivilegedHelperTools" "$prefix/Library/LaunchDaemons"
    if [ ! -d "$prefix/Applications/$appdir" ]; then
        cp -a --reflink=always "$ROOT/samples/office2016/installed/Applications/$appdir" "$prefix/Applications/" >> "$LOGS/launch-$key-copy.txt" 2>&1
        note "copy_$key" "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "reflink copy $appdir"
    fi
    cp -a "$ROOT/samples/office2016/installed/Library/PrivilegedHelperTools/com.microsoft.office.licensingV2.helper" "$prefix/Library/PrivilegedHelperTools/" 2>/dev/null || true
    cp -a "$ROOT/samples/office2016/installed/Library/LaunchDaemons/com.microsoft.office.licensingV2.helper.plist" "$prefix/Library/LaunchDaemons/" 2>/dev/null || true

    local log=$LOGS/launch-$key.txt
    local rcfile=$LOGS/launch-$key.rc
    rm -f "$rcfile"
    (
      timeout -s KILL 45 darling shell env DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
        DYLD_PRINT_LIBRARIES=1 DYLD_PRINT_INITIALIZERS=1 \
        "/Applications/$appdir/Contents/MacOS/$exename" </dev/null > "$log" 2>&1
      echo $? > "$rcfile"
    ) &
    local pid=$!
    local windows=$LOGS/launch-$key-windows.txt
    : > "$windows"
    local i=0
    while kill -0 $pid 2>/dev/null && [ $i -lt 16 ]; do
        python3 "$ROOT/tools/x11_list_windows.py" :98 >> "$windows" 2>&1
        if grep -q 'map_state=2' "$windows"; then break; fi
        sleep 1
        i=$((i+1))
    done
    wait $pid 2>/dev/null
    local rc=$(cat "$rcfile" 2>/dev/null || echo 999)
    python3 "$ROOT/tools/x11_list_windows.py" :98 >> "$windows" 2>&1
    local loaded=$(grep -c '^dyld: loaded:' "$log" 2>/dev/null || true)
    local missing_lib=$(grep -m1 'Library not loaded:' "$log" 2>/dev/null | head -1)
    local missing_sym=$(grep -m1 'Symbol not found:' "$log" 2>/dev/null | head -1)
    local first_fatal=$(grep -vE '^dyld: (loaded:|calling initializer)' "$log" 2>/dev/null | grep -m1 -E 'Library not loaded|Symbol not found|abort_with_payload|uncaught exception|EXC_BAD|Fatal|fatal error|Segmentation fault|Illegal instruction' | head -1)
    if [ -z "$first_fatal" ]; then
        first_fatal="no explicit dyld/symbol error (exit rc=$rc)"
    fi
    local win_count=$(grep -c 'map_state=2' "$windows" 2>/dev/null || true)
    local init_lines=$(grep -c -i 'initializer' "$log" 2>/dev/null || true)
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$key" "$rc" "$loaded" "$missing_lib" "$missing_sym" "$first_fatal" \
        "$win_count" "$init_lines" "$prefix" "$log" >> "$LOGS/launch-summary.tsv"
    echo "[$key] rc=$rc loaded=$loaded windows=$win_count init_lines=$init_lines first=$first_fatal"
    timeout -s KILL 20 darling shutdown > "$LOGS/launch-$key-shutdown.txt" 2>&1 || true
    unset DPREFIX
    return 0
}

echo "== M0 Mach-O scan regression =="
bash "$ROOT/tests/test_macho_scan.sh" > "$LOGS/m0-test-macho-scan.txt" 2>&1
note m0_test_macho_scan "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "tests/test_macho_scan.sh"
bash "$ROOT/tests/test_macho_scan_m1.sh" > "$LOGS/m1-test-macho-scan.txt" 2>&1
note m1_test_macho_scan "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "tests/test_macho_scan_m1.sh"

echo "== M2 JSC verify =="
python3 "$ROOT/tools/m2_jsc_verify.py" --root "$DARLING_ROOT" --json "$LOGS/05-jsc-verify.json" > "$LOGS/05-jsc-verify.txt" 2>&1
note jsc_framework_verify "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "$LOGS/05-jsc-verify.txt"

echo "== compile guest tests =="
compile_guest hello "$ROOT/tests/guest/hello.c" -Wl,-sdk_version,10.15
compile_guest foundation "$ROOT/tests/guest/foundation_test.m" -framework Foundation -fobjc-arc -fblocks -Wl,-sdk_version,10.15
compile_guest objc_runtime_test "$ROOT/tests/guest/objc_runtime_test.m" -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile_guest appkit_window_test "$ROOT/tests/guest/appkit_window_test.m" -framework AppKit -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile_guest framework_smoke "$ROOT/tests/guest/framework_smoke.m" -framework Foundation -framework AppKit -framework CoreFoundation -framework CoreGraphics -framework CoreText -framework QuartzCore -framework Security -fobjc-arc -Wl,-sdk_version,10.15
compile_guest jsc_test "$ROOT/tests/guest/jsc_test.c" -framework JavaScriptCore -Wl,-sdk_version,10.15
compile_guest coretext_font_names_test "$ROOT/tests/guest/coretext_font_names_test.m" -framework CoreText -framework CoreFoundation -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile_guest coreimage_constants_test "$ROOT/tests/guest/coreimage_constants_test.m" -framework CoreImage -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile_guest coregraphics_pdf_keys_test "$ROOT/tests/guest/coregraphics_pdf_keys_test.m" -framework CoreGraphics -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile_guest addressbook_c_api_test "$ROOT/tests/guest/addressbook_c_api_test.m" -framework AddressBook -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile_guest coremedia_textmarkup_test "$ROOT/tests/guest/coremedia_textmarkup_test.c" -framework CoreMedia -framework CoreFoundation -Wl,-sdk_version,10.15
compile_guest avfoundation_media_constants_test "$ROOT/tests/guest/avfoundation_media_constants_test.m" -framework AVFoundation -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile_guest nsfontcollection_coretext_test "$ROOT/tests/guest/nsfontcollection_coretext_test.m" -framework AppKit -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile_guest coreservices_symbols_test "$ROOT/tests/guest/coreservices_symbols_test.c" -framework CoreServices -framework CoreFoundation -Wl,-sdk_version,10.15
compile_guest cf_boundpair_url_test "$ROOT/tests/guest/cf_boundpair_url_test.c" -framework CoreFoundation -Wl,-sdk_version,10.15

echo "== create shared dprefix-m2 =="
export DPREFIX=$ROOT/dprefix-m2
if [ ! -f "$ROOT/dprefix-m2/.darling-prefix" ]; then
    timeout -s KILL 60 darling prefix create "$ROOT/dprefix-m2" > "$LOGS/dprefix-m2-create.txt" 2>&1
    note prefix_m2 "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "$ROOT/dprefix-m2"
fi

GUEST_ROOT=/Volumes/SystemRoot$ROOT
echo "== M0 runtime regression on M2 install =="
run_guest_test m0_hello "$GUEST_ROOT/tests/bin-m2/hello"
run_guest_test m0_shell_echo /bin/echo "M2_M0_REGRESSION_OK"
run_guest_test m0_foundation "$GUEST_ROOT/tests/bin-m2/foundation"
run_guest_test m0_objc "$GUEST_ROOT/tests/bin-m2/objc_runtime_test"
run_guest_test m0_smoke "$GUEST_ROOT/tests/bin-m2/framework_smoke"
run_guest_test m0_appkit env DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 M0_HOLD=1 "$GUEST_ROOT/tests/bin-m2/appkit_window_test"

echo "== M2 JSC functional test =="
run_guest_test m2_jsc "$GUEST_ROOT/tests/bin-m2/jsc_test"

echo "== M2 CoreText font enumeration test =="
run_guest_test m2_coretext_fonts "$GUEST_ROOT/tests/bin-m2/coretext_font_names_test"

echo "== M2 framework symbol/API tests =="
run_guest_test m2_coreimage_constants "$GUEST_ROOT/tests/bin-m2/coreimage_constants_test"
run_guest_test m2_coregraphics_pdf_keys "$GUEST_ROOT/tests/bin-m2/coregraphics_pdf_keys_test"
run_guest_test m2_addressbook_c_api "$GUEST_ROOT/tests/bin-m2/addressbook_c_api_test"
run_guest_test m2_coremedia_textmarkup "$GUEST_ROOT/tests/bin-m2/coremedia_textmarkup_test"
run_guest_test m2_avfoundation_media_constants "$GUEST_ROOT/tests/bin-m2/avfoundation_media_constants_test"
run_guest_test m2_nsfontcollection "$GUEST_ROOT/tests/bin-m2/nsfontcollection_coretext_test"
run_guest_test m2_coreservices_symbols "$GUEST_ROOT/tests/bin-m2/coreservices_symbols_test"
run_guest_test m2_cf_boundpair_url "$GUEST_ROOT/tests/bin-m2/cf_boundpair_url_test"

timeout -s KILL 20 darling shutdown > "$LOGS/dprefix-m2-shutdown.txt" 2>&1 || true
unset DPREFIX

echo "== three app static scans (M2) =="
(python3 "$ROOT/tools/macho_scan.py" "$ROOT/samples/office2016/installed/Applications/Microsoft Word.app" --arch x86_64 --darling-root "$DARLING_ROOT" --json "$LOGS/20-scan-word.json" --tsv "$LOGS/20-scan-word.tsv" --tsv-libraries "$LOGS/20-scan-word-libs.tsv" > "$LOGS/20-scan-word.txt" 2>&1; echo "RC=$?" >> "$LOGS/20-scan-word.txt") &
P1=$!
(python3 "$ROOT/tools/macho_scan.py" "$ROOT/samples/office2016/installed/Applications/Microsoft Excel.app" --arch x86_64 --darling-root "$DARLING_ROOT" --json "$LOGS/21-scan-excel.json" --tsv "$LOGS/21-scan-excel.tsv" --tsv-libraries "$LOGS/21-scan-excel-libs.tsv" > "$LOGS/21-scan-excel.txt" 2>&1; echo "RC=$?" >> "$LOGS/21-scan-excel.txt") &
P2=$!
(python3 "$ROOT/tools/macho_scan.py" "$ROOT/samples/office2016/installed/Applications/Microsoft PowerPoint.app" --arch x86_64 --darling-root "$DARLING_ROOT" --json "$LOGS/22-scan-powerpoint.json" --tsv "$LOGS/22-scan-powerpoint.tsv" --tsv-libraries "$LOGS/22-scan-powerpoint-libs.tsv" > "$LOGS/22-scan-powerpoint.txt" 2>&1; echo "RC=$?" >> "$LOGS/22-scan-powerpoint.txt") &
P3=$!
wait $P1 $P2 $P3
note scan_word "$(grep -q 'RC=0' "$LOGS/20-scan-word.txt" && echo PASS || echo FAIL)" "$LOGS/20-scan-word.txt"
note scan_excel "$(grep -q 'RC=0' "$LOGS/21-scan-excel.txt" && echo PASS || echo FAIL)" "$LOGS/21-scan-excel.txt"
note scan_powerpoint "$(grep -q 'RC=0' "$LOGS/22-scan-powerpoint.txt" && echo PASS || echo FAIL)" "$LOGS/22-scan-powerpoint.txt"

echo "== M1/M2 diff =="
python3 "$ROOT/tools/m2_diff.py" --m1-dir "$ROOT/logs/m1" --m2-dir "$LOGS" --tsv "$ROOT/reports/M2-SYMBOL-DIFF.tsv" > "$LOGS/23-m1-m2-diff.txt" 2>&1
note m1_m2_diff "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "$ROOT/reports/M2-SYMBOL-DIFF.tsv"

echo "== independent app launches =="
printf 'app\trc\tloaded_libs\tmissing_lib\tmissing_symbol\tfirst_fatal\twindow_count\tinitializer_lines\tprefix\tlog\n' > "$LOGS/launch-summary.tsv"
app_launch word "Microsoft Word.app" "Microsoft Word" "Microsoft Word"
app_launch excel "Microsoft Excel.app" "Microsoft Excel" "Microsoft Excel"
app_launch powerpoint "Microsoft PowerPoint.app" "Microsoft PowerPoint" "Microsoft PowerPoint"

echo "== summary =="
cat "$LOGS/run-summary.tsv"
echo "--- launches ---"
cat "$LOGS/launch-summary.tsv"
