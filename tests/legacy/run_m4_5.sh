#!/usr/bin/env bash
# M4.5 automated regression entry point.
# Covers:
#   1. M0/M1/M2/M3/M4 core regression (tests/run_m4.sh)
#   2. M4.5 guest unit tests (constant_color_uaf_test, gstate_copy_test, libuaftrace)
#   3. Word (10x open .docx) & PowerPoint (10x launch) stability checks
#   4. Three-app local document opening & screenshot archiving (.docx, .xlsx, .pptx)
#   5. opt/darling-slim runtime audit + isolated smoke test
#   6. zstd compression of large logs (>1M)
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
export DISPLAY=:98
export DARLING_APPKIT_BACKEND=x11

LOGS=$ROOT/logs/m4.5
BIN=$ROOT/tests/bin-m4_5
PREFIX=$ROOT/dprefix-m4.5
SLIM_ROOT=$ROOT/opt/darling-slim
SLIM_PREFIX=$ROOT/dprefix-slim
SAMPLES=$ROOT/samples/m4.5

mkdir -p "$LOGS" "$BIN"
: > "$LOGS/run-summary.tsv"
printf 'test\tstatus\tdetail\n' >> "$LOGS/run-summary.tsv"
FAILS=0

note() {
    printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$LOGS/run-summary.tsv"
    echo "[$1] $2: $3"
    if [ "$2" = FAIL ]; then FAILS=$((FAILS + 1)); fi
}

start_xvfb() {
    for p in $(pgrep -f '^Xvfb :98 ' 2>/dev/null); do kill "$p" 2>/dev/null || true; done
    sleep 0.5
    Xvfb :98 -screen 0 1280x800x24 -nolisten tcp > "$LOGS/regress-xvfb.txt" 2>&1 &
    XVFB_PID=$!
    trap 'kill $XVFB_PID 2>/dev/null || true; timeout -s KILL 10 darling shutdown >/dev/null 2>&1 || true' EXIT
    sleep 1
}

echo "== 1. M4 full regression (M0/M1/M2/M3/M4) =="
bash "$ROOT/tests/run_m4.sh" > "$LOGS/m4-regression.txt" 2>&1
m4_rc=$?
m4_fails=$(awk -F'\t' '$2 == "FAIL" {c++} END {print c+0}' "$ROOT/logs/m4/run-summary.tsv" 2>/dev/null)
m4_total=$(awk -F'\t' 'NR > 1 {c++} END {print c+0}' "$ROOT/logs/m4/run-summary.tsv" 2>/dev/null)
note m4_full_regression \
    "$([ $m4_rc -eq 0 ] && [ "${m4_fails:-1}" -eq 0 ] && echo PASS || echo FAIL)" \
    "tests=${m4_total:-0} fails=${m4_fails:-unknown} rc=$m4_rc log=$LOGS/m4-regression.txt"

start_xvfb

echo "== 2. build & run M4.5 guest tests =="
"$GUEST_CC" -o "$BIN/constant_color_uaf_test" "$ROOT/tests/m4_5/constant_color_uaf_test.m" -g \
    -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 > "$LOGS/compile-constant_color_uaf_test.txt" 2>&1
note compile_constant_color_uaf_test "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "bin=$BIN/constant_color_uaf_test"

"$GUEST_CC" -o "$BIN/gstate_copy_test" "$ROOT/tests/m4_5/gstate_copy_test.m" -g \
    -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 > "$LOGS/compile-gstate_copy_test.txt" 2>&1
note compile_gstate_copy_test "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "bin=$BIN/gstate_copy_test"

"$GUEST_CC" -o "$BIN/libuaftrace.dylib" "$ROOT/tests/m4_5/uaf_trace.mm" -g \
    -dynamiclib -D_XOPEN_SOURCE=600 -framework AppKit -framework Foundation -lc++ -lc++abi \
    -Wl,-sdk_version,10.15 > "$LOGS/compile-libuaftrace.txt" 2>&1
note compile_libuaftrace "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "bin=$BIN/libuaftrace.dylib"

export DPREFIX=$PREFIX
timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true
for t in constant_color_uaf_test gstate_copy_test; do
    timeout -s KILL 45 darling shell env DPREFIX="$PREFIX" DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
        "/Volumes/SystemRoot$BIN/$t" </dev/null > "$LOGS/regress-run-$t.txt" 2>&1
    rc=$?
    v=PASS
    [ $rc -ne 0 ] && v=FAIL
    grep -q 'fails=0' "$LOGS/regress-run-$t.txt" || v=FAIL
    note "runtime_$t" "$v" "rc=$rc $(tail -1 "$LOGS/regress-run-$t.txt")"
done

echo "== 3. Word 10x open .docx & PowerPoint 10x launch stability =="
run_stability() {
    local tag=$1
    local app=$2
    local doc=$3
    local min_wins=$4
    local timeout_s=$5
    local tsv="$LOGS/regress-stability-$tag.tsv"
    printf 'run\trc\twindow\tuaf\tnscopy\ttop_frame\tsignal\n' > "$tsv"
    local wins=0 uafs=0 nscopys=0 other_crashes=0
    for i in $(seq 1 10); do
        local clog="$LOGS/regress-$tag-$i-crash.log"
        local rlog="$LOGS/regress-$tag-$i-run.txt"
        rm -f "$clog" "$rlog"
        timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true
        if [ -n "$doc" ]; then
            (timeout -s KILL "$timeout_s" darling shell env DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
                DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$ROOT/tests/bin-m3/libm3crash.dylib \
                M3_CRASH_OUT=/Volumes/SystemRoot$clog \
                "/Applications/$app.app/Contents/MacOS/$app" \
                "/Volumes/SystemRoot$doc" </dev/null > "$rlog" 2>&1) &
        else
            (timeout -s KILL "$timeout_s" darling shell env DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
                DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$ROOT/tests/bin-m3/libm3crash.dylib \
                M3_CRASH_OUT=/Volumes/SystemRoot$clog \
                "/Applications/$app.app/Contents/MacOS/$app" </dev/null > "$rlog" 2>&1) &
        fi
        local PID=$!
        local win=0
        for s in $(seq 1 $((timeout_s - 6))); do
            if python3 "$ROOT/tools/x11_list_windows.py" :98 2>/dev/null | grep -q 'map_state=2'; then win=1; fi
            kill -0 $PID 2>/dev/null || break
            sleep 1
        done
        kill -9 $PID 2>/dev/null || true
        wait $PID 2>/dev/null; local rc=$?
        [ $win -eq 1 ] && wins=$((wins + 1))
        local uaf=0 nsc=0 sig=none top=none
        if [ -s "$clog" ] && grep -qE '^=== (CRASH_SIGNAL|UNCAUGHT_OBJECTIVE_C_EXCEPTION|CXX_TERMINATE) ===' "$clog"; then
            local sym
            sym=$(python3 "$ROOT/tools/m3_symbolize.py" "$clog" 2>/dev/null)
            sig=$(echo "$sym" | awk '/^signal=/{print $1; exit}')
            top=$(echo "$sym" | awk '/^#0 /{print $3, $4; exit}')
            if echo "$sym" | grep -q 'objc_release' && echo "$sym" | grep -q '_instantiateWithNameTable'; then
                uaf=1; uafs=$((uafs + 1))
            elif echo "$sym" | grep -q '_object_copyFromZone'; then
                nsc=1; nscopys=$((nscopys + 1))
            else
                other_crashes=$((other_crashes + 1))
            fi
        fi
        printf '%d\t%d\t%d\t%d\t%d\t%s\t%s\n' "$i" "$rc" "$win" "$uaf" "$nsc" "$top" "$sig" >> "$tsv"
    done
    local v=PASS
    if [ $uafs -gt 0 ] || [ $nscopys -gt 0 ] || [ $wins -lt $min_wins ]; then v=FAIL; fi
    note "stability_${tag}_10x" "$v" "wins=${wins}/10 uaf=${uafs} nscopy=${nscopys} other_crash=${other_crashes} tsv=$tsv"
}

run_stability word "Microsoft Word" "$SAMPLES/sample.docx" 8 22
run_stability ppt "Microsoft PowerPoint" "" 5 18

echo "== 4. Three-app local document opening & screenshots =="
open_and_capture() {
    local tag=$1
    local app=$2
    local doc=$3
    local clog="$LOGS/regress-doc-$tag-crash.log"
    local rlog="$LOGS/regress-doc-$tag-run.txt"
    local wlog="$LOGS/regress-doc-$tag-windows.txt"
    local png="$LOGS/regress-doc-$tag.png"
    rm -f "$clog" "$rlog" "$wlog" "$png"
    timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true
    (timeout -s KILL 35 darling shell env DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
        DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$ROOT/tests/bin-m3/libm3crash.dylib \
        M3_CRASH_OUT=/Volumes/SystemRoot$clog \
        "/Applications/$app.app/Contents/MacOS/$app" \
        "/Volumes/SystemRoot$doc" </dev/null > "$rlog" 2>&1) &
    local PID=$!
    local win=0
    for s in $(seq 1 18); do
        python3 "$ROOT/tools/x11_list_windows.py" :98 > "$wlog" 2>&1
        if grep -q 'map_state=2' "$wlog"; then
            win=1
            if [ $s -ge 10 ]; then break; fi
        fi
        kill -0 $PID 2>/dev/null || break
        sleep 1
    done
    if [ $win -eq 1 ]; then
        sleep 2
        python3 "$ROOT/tools/x11_list_windows.py" :98 > "$wlog" 2>&1
        ffmpeg -hide_banner -loglevel error -f x11grab -video_size 1280x800 -i :98 -frames:v 1 -y "$png" >/dev/null 2>&1 || true
    fi
    kill -9 $PID 2>/dev/null || true; wait $PID 2>/dev/null || true
    local crashed=0
    if [ -s "$clog" ] && grep -qE '^=== (CRASH_SIGNAL|UNCAUGHT_OBJECTIVE_C_EXCEPTION|CXX_TERMINATE) ===' "$clog"; then
        crashed=1
    fi
    note "doc_open_$tag" "$([ $win -eq 1 ] && [ $crashed -eq 0 ] && echo PASS || echo FAIL)" \
        "window=$win crash=$crashed png=$png"
}

open_and_capture word "Microsoft Word" "$SAMPLES/sample.docx"
open_and_capture excel "Microsoft Excel" "$SAMPLES/sample.xlsx"
open_and_capture powerpoint "Microsoft PowerPoint" "$SAMPLES/sample.pptx"

echo "== 5. opt/darling-slim smoke test =="
timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true
if [ ! -d "$SLIM_ROOT/libexec/darling" ]; then
    python3 "$ROOT/tools/prune_runtime.py" --source "$ROOT/opt/darling-m2" --output "$SLIM_ROOT" --apply \
        --runtime-log "$LOGS/uaf-trace.log" --runtime-log "$ROOT/logs/m4/doc-open-crash.log" \
        --runtime-log "$ROOT/logs/m3/powerpoint-crash.log" --runtime-log "$ROOT/logs/m3/powerpoint-crash4.log" \
        --runtime-log "$ROOT/logs/m3/regress-excel-crash.log" --runtime-log "$ROOT/logs/m3/excel-crash.log" \
        --scan-tsv "$ROOT/logs/m1/20-scan-word-libs.tsv.zst" \
        --scan-tsv "$ROOT/logs/m1/21-scan-excel-libs.tsv.zst" \
        --scan-tsv "$ROOT/logs/m1/22-scan-powerpoint-libs.tsv.zst" \
        --manifest "$LOGS/prune-manifest.json" > "$LOGS/regress-slim-prune.txt" 2>&1
fi
[ -d "$SLIM_PREFIX" ] || { cp -a --reflink=always "$PREFIX" "$SLIM_PREFIX" && rm -f "$SLIM_PREFIX/.darlingserver.sock"; }

(
    export DARLING_ROOT=$SLIM_ROOT/libexec/darling
    export PATH=$SLIM_ROOT/bin:$PATH
    export DPREFIX=$SLIM_PREFIX
    timeout -s KILL 30 darling shell /bin/echo slim-ok </dev/null > "$LOGS/regress-slim-boot.txt" 2>&1
    boot_rc=$?
    timeout -s KILL 20 darling shell /bin/launchctl list </dev/null > "$LOGS/regress-slim-launchctl.txt" 2>&1
    daemons_ok=1
    for d in launchservicesd trustd authd cfprefsd loginkeychain; do
        grep -q "$d" "$LOGS/regress-slim-launchctl.txt" || daemons_ok=0
    done
    timeout -s KILL 45 darling shell env DPREFIX="$SLIM_PREFIX" DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
        "/Volumes/SystemRoot$BIN/constant_color_uaf_test" </dev/null > "$LOGS/regress-slim-cc.txt" 2>&1
    cc_rc=$?
    timeout -s KILL 45 darling shell env DPREFIX="$SLIM_PREFIX" DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
        "/Volumes/SystemRoot$BIN/gstate_copy_test" </dev/null > "$LOGS/regress-slim-gs.txt" 2>&1
    gs_rc=$?
    rm -f "$LOGS/regress-slim-word-crash.log" "$LOGS/regress-slim-word-windows.txt" "$LOGS/regress-slim-word.png"
    (timeout -s KILL 35 darling shell env DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
        DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$ROOT/tests/bin-m3/libm3crash.dylib \
        M3_CRASH_OUT=/Volumes/SystemRoot$LOGS/regress-slim-word-crash.log \
        "/Applications/Microsoft Word.app/Contents/MacOS/Microsoft Word" \
        "/Volumes/SystemRoot$SAMPLES/sample.docx" </dev/null > "$LOGS/regress-slim-word-run.txt" 2>&1) &
    WPID=$!
    win=0
    for s in $(seq 1 18); do
        python3 "$ROOT/tools/x11_list_windows.py" :98 > "$LOGS/regress-slim-word-windows.txt" 2>&1
        if grep -q 'map_state=2' "$LOGS/regress-slim-word-windows.txt"; then
            win=1
            if [ $s -ge 10 ]; then break; fi
        fi
        kill -0 $WPID 2>/dev/null || break
        sleep 1
    done
    if [ $win -eq 1 ]; then
        sleep 2
        ffmpeg -hide_banner -loglevel error -f x11grab -video_size 1280x800 -i :98 -frames:v 1 -y "$LOGS/regress-slim-word.png" >/dev/null 2>&1 || true
    fi
    kill -9 $WPID 2>/dev/null || true; wait $WPID 2>/dev/null || true
    wcrash=0
    if [ -s "$LOGS/regress-slim-word-crash.log" ] && grep -qE '^=== (CRASH_SIGNAL|UNCAUGHT_OBJECTIVE_C_EXCEPTION|CXX_TERMINATE) ===' "$LOGS/regress-slim-word-crash.log"; then
        wcrash=1
    fi
    timeout -s KILL 20 darling shutdown >/dev/null 2>&1 || true
    echo "$boot_rc $daemons_ok $cc_rc $gs_rc $win $wcrash" > "$LOGS/regress-slim-status.txt"
)
read -r s_boot s_daemons s_cc s_gs s_win s_wcrash < "$LOGS/regress-slim-status.txt"
slim_v=PASS
[ "${s_boot:-1}" -eq 0 ] && [ "${s_daemons:-0}" -eq 1 ] && [ "${s_cc:-1}" -eq 0 ] && \
    [ "${s_gs:-1}" -eq 0 ] && [ "${s_win:-0}" -eq 1 ] && [ "${s_wcrash:-1}" -eq 0 ] || slim_v=FAIL
note slim_runtime_smoke "$slim_v" "boot_rc=$s_boot daemons=$s_daemons cc_rc=$s_cc gs_rc=$s_gs word_win=$s_win word_crash=$s_wcrash"

echo "== 6. compress large logs (zstd) =="
if command -v zstd >/dev/null 2>&1; then
    find "$LOGS" -type f -size +1M ! -name '*.zst' -print0 | xargs -0 -r zstd -q -f --rm
fi

echo "== summary =="
cat "$LOGS/run-summary.tsv"
echo "M4_5_RESULT $([ $FAILS -eq 0 ] && echo PASS || echo FAIL) failures=$FAILS"
exit $([ $FAILS -eq 0 ] && echo 0 || echo 1)
