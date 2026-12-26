#!/usr/bin/env bash
# M0 runtime verification in an isolated DPREFIX.
# Requires a completed Darling build + install in opt/darling (see reports/BUILD.md).
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export DARLING_SRC=$ROOT/upstream/darling
export DARLING_BUILD=$ROOT/build
export DARLING_ROOT=$ROOT/opt/darling/libexec/darling
export PATH="$ROOT/opt/darling/bin:$PATH"
export DPREFIX=$ROOT/dprefix-m0
export DARLING_ROOTLESS=1
export DARLING_DISABLE_PTRAUTH=1
export GUEST_CC=$ROOT/upstream/darling-skills/darling-guest-testing/scripts/guest-cc.sh

BIN=$ROOT/tests/bin
LOGS=$ROOT/logs
mkdir -p "$BIN" "$LOGS"
GUEST_ROOT=/Volumes/SystemRoot$ROOT

# Use a private Xvfb display and force the X11 backend for the whole container.
Xvfb :99 -screen 0 1280x800x24 -nolisten tcp > "$LOGS/runtime-xvfb.txt" 2>&1 &
XVFB_PID=$!
sleep 1
export DISPLAY=:99
unset WAYLAND_DISPLAY
export DARLING_APPKIT_BACKEND=x11
trap 'kill $XVFB_PID 2>/dev/null || true' EXIT

echo "== shutdown previous container (if any) =="
timeout -s KILL 20 darling shutdown > "$LOGS/runtime-shutdown-pre.txt" 2>&1 || true

echo "== compile guest tests =="
compile() {
    local name=$1; shift
    "$GUEST_CC" -o "$BIN/$name" "$@" > "$LOGS/runtime-compile-$name.txt" 2>&1
    local rc=$?
    echo "compile $name rc=$rc" | tee -a "$LOGS/runtime-summary.txt"
    if [ $rc -ne 0 ]; then cat "$LOGS/runtime-compile-$name.txt"; fi
}
: > "$LOGS/runtime-summary.txt"
compile hello "$ROOT/tests/guest/hello.c" -Wl,-sdk_version,10.15
compile foundation "$ROOT/tests/guest/foundation_test.m" -framework Foundation -fobjc-arc -fblocks -Wl,-sdk_version,10.15
compile objc_runtime_test "$ROOT/tests/guest/objc_runtime_test.m" -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile appkit_window_test "$ROOT/tests/guest/appkit_window_test.m" -framework AppKit -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15
compile framework_smoke "$ROOT/tests/guest/framework_smoke.m" -framework Foundation -framework AppKit -framework CoreFoundation -framework CoreGraphics -framework CoreText -framework QuartzCore -framework Security -fobjc-arc -Wl,-sdk_version,10.15
ls -l "$BIN" > "$LOGS/runtime-compiled-binaries.txt" 2>&1

echo "== create isolated prefix =="
darling prefix create "$DPREFIX" > "$LOGS/runtime-prefix-create.txt" 2>&1
echo "prefix_create_rc=$?" >> "$LOGS/runtime-prefix-create.txt"
tail -5 "$LOGS/runtime-prefix-create.txt"
darling status --json > "$LOGS/runtime-status.json" 2>&1

run_guest() {
    local name=$1; shift
    timeout -s KILL 60 darling shell "$@" </dev/null > "$LOGS/runtime-$name.txt" 2>&1
    local rc=$?
    echo "$name rc=$rc" >> "$LOGS/runtime-summary.txt"
    tail -6 "$LOGS/runtime-$name.txt"
}

echo "== Mach-O loading =="
run_guest hello "$GUEST_ROOT/tests/bin/hello"
run_guest shell-echo /bin/echo "DARLING_SHELL_ECHO_OK"

echo "== Foundation =="
run_guest foundation "$GUEST_ROOT/tests/bin/foundation_test"

echo "== Objective-C runtime =="
run_guest objc "$GUEST_ROOT/tests/bin/objc_runtime_test"

echo "== Framework smoke (CF/CG/CT/QuartzCore/Security) =="
run_guest smoke "$GUEST_ROOT/tests/bin/framework_smoke"

echo "== AppKit window under Xvfb :99 =="
( timeout -s KILL 30 darling shell env M0_HOLD=1 "$GUEST_ROOT/tests/bin/appkit_window_test" \
    </dev/null > "$LOGS/runtime-appkit.txt" 2>&1; echo "appkit rc=$?" >> "$LOGS/runtime-summary.txt" ) &
APP_PID=$!
sleep 3
python3 "$ROOT/tools/x11_list_windows.py" :99 > "$LOGS/runtime-appkit-x11-windows.txt" 2>&1
cat "$LOGS/runtime-appkit-x11-windows.txt"
wait $APP_PID
tail -12 "$LOGS/runtime-appkit.txt"

echo "== TextEdit =="
timeout -s KILL 30 darling shell sh -c "/Applications/TextEdit.app/Contents/MacOS/TextEdit & sleep 4" \
    </dev/null > "$LOGS/runtime-textedit-launch.txt" 2>&1
echo "textedit-launch rc=$?" >> "$LOGS/runtime-summary.txt"
sleep 1
python3 "$ROOT/tools/x11_list_windows.py" :99 > "$LOGS/runtime-textedit-windows.txt" 2>&1
cat "$LOGS/runtime-textedit-windows.txt"
timeout -s KILL 20 darling shell ps -ax > "$LOGS/runtime-textedit-ps.txt" 2>&1 || true
grep -i -E 'TextEdit' "$LOGS/runtime-textedit-ps.txt" >> "$LOGS/runtime-summary.txt" 2>/dev/null || true
cat "$LOGS/runtime-textedit-launch.txt"

echo "== Finder =="
timeout -s KILL 30 darling shell sh -c "/System/Library/CoreServices/Finder.app/Contents/MacOS/Finder & sleep 4" \
    </dev/null > "$LOGS/runtime-finder-launch.txt" 2>&1
echo "finder-launch rc=$?" >> "$LOGS/runtime-summary.txt"
sleep 1
python3 "$ROOT/tools/x11_list_windows.py" :99 > "$LOGS/runtime-finder-windows.txt" 2>&1
cat "$LOGS/runtime-finder-windows.txt"
timeout -s KILL 20 darling shell ps -ax > "$LOGS/runtime-finder-ps.txt" 2>&1 || true
grep -i -E 'Finder' "$LOGS/runtime-finder-ps.txt" >> "$LOGS/runtime-summary.txt" 2>/dev/null || true
cat "$LOGS/runtime-finder-launch.txt"

echo "== shutdown =="
timeout -s KILL 30 darling shutdown > "$LOGS/runtime-shutdown.txt" 2>&1
echo "shutdown rc=$?" >> "$LOGS/runtime-shutdown.txt"
cat "$LOGS/runtime-summary.txt"
