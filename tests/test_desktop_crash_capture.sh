#!/usr/bin/env bash
# Exercise the launcher against a fake Darling installation without starting a guest.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf -- "$TMP"' EXIT
cd "$TMP"
mkdir -p "test root"
cd "test root"
mkdir -p tools dprefix-m7 tests/build opt/darling-m2/{bin,libexec/darling}
cp "$ROOT/tools/run_office_desktop.sh" tools/
export DISPLAY=:99 XAUTHORITY="$PWD/mock authority" XMODIFIERS=@im=none
cat > opt/darling-m2/bin/darling <<'MOCK'
#!/usr/bin/env bash
set -eu
printf '%s\n' "$@" > arguments
exit 139
MOCK
chmod +x opt/darling-m2/bin/darling

expect_launch_status() {
    local expected=$1 actual=0
    shift
    tools/run_office_desktop.sh ppt "$@" </dev/null > output 2> errors || actual=$?
    if [ "$actual" != "$expected" ]; then
        cat errors >&2
        echo "Expected status $expected, got $actual" >&2
        exit 1
    fi
}

expect_launch_status 0 --capture-crash --dry-run
grep -Fq M3_CRASH_OUT output
test ! -e logs
test ! -e arguments
expect_launch_status 2 --capture-crash --kill
expect_launch_status 1 --capture-crash
test ! -e arguments
test ! -e logs

expect_launch_status 139
if grep -Eq 'M3_CRASH_OUT|DYLD_INSERT_LIBRARIES' arguments; then exit 1; fi
test ! -e logs

touch tests/build/libm3crash.dylib
touch 'my slides.pptx'
for i in 1 2; do
    expect_launch_status 139 --capture-crash -- 'my slides.pptx'
    report="$(sed -n 's/^M3_CRASH_LOG=//p' errors)"
    test -f "$report"
    test "$(stat -c %a "$report")" = 600
    grep -Fxq "DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$PWD/tests/build/libm3crash.dylib" arguments
    grep -Fxq "M3_CRASH_OUT=/Volumes/SystemRoot$report" arguments
    test "$(tail -n 2 arguments | head -n 1)" = "/Applications/Microsoft PowerPoint.app/Contents/MacOS/Microsoft PowerPoint"
    test "$(tail -n 1 arguments)" = "/Volumes/SystemRoot$PWD/my slides.pptx"
    if [ "$i" = 1 ]; then
        first="$report"
        printf 'previous report\n' > "$first"
    fi
done
test "$first" != "$report"
grep -Fxq 'previous report' "$first"
echo "PASS desktop crash capture"
