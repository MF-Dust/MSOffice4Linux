#!/usr/bin/env bash
# Check the exact arguments delivered to Darling without touching a real prefix.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -r -- "$TMP"' EXIT
cd "$TMP"
mkdir -p tools "test prefix" opt/darling-{m2,slim}/{bin,libexec/darling}
cp "$ROOT/tools/run_office_desktop.sh" tools/
export DISPLAY=:99 XAUTHORITY="$PWD/mock authority" XMODIFIERS=@im=none
cat > opt/darling-m2/bin/darling <<'MOCK'
#!/usr/bin/env bash
set -eu
printf '%s\n' "$DPREFIX" "$DARLING_ROOT" "$@" > arguments
exit 17
MOCK
chmod +x opt/darling-m2/bin/darling
cp opt/darling-{m2,slim}/bin/darling

run_launcher() {
    local status=0 expected=$1
    shift
    tools/run_office_desktop.sh "$1" --prefix "$PWD/test prefix" "${@:2}" </dev/null > output 2> errors || status=$?
    if [ "$status" != "$expected" ]; then
        cat errors >&2
        echo "Expected status $expected, got $status" >&2
        exit 1
    fi
}

run_launcher 0 ppt --reopen --dry-run
grep -Fq '/usr/bin/open' output
grep -Fq 'PowerPoint.app' output
run_launcher 2 ppt --reopen --kill
run_launcher 2 ppt --capture-crash --reopen
run_launcher 2 ppt --reopen -- 'my slides.pptx'
run_launcher 2 ppt 'my slides.pptx' --reopen
run_launcher 0 ppt --open-running --dry-run -- "/Users/guest/test.pptx"
grep -Fq 'open_running' output
run_launcher 2 ppt --open-running
run_launcher 2 ppt --open-running --reopen -- /guest.pptx
run_launcher 2 ppt --open-running --capture-crash -- /guest.pptx
run_launcher 2 ppt --open-running --kill -- /guest.pptx
run_launcher 2 ppt --open-running -- /guest.pptx /extra.pptx
run_launcher 2 ppt --open-running /guest.pptx -- /extra.pptx
run_launcher 1 ppt --open-running -- /guest.pptx
grep -Fq 'open_running' errors
test ! -e arguments
test ! -e logs

mkdir -p tests/build
touch tests/build/open_running '演示 #1.pptx'
chmod +x tests/build/open_running
for name in Word Excel PowerPoint; do
    for runtime in m2 slim; do
        options=()
        if [ "$runtime" = slim ]; then options+=(--slim); fi
        run_launcher 17 "$name" "${options[@]}" --reopen
        test "$(head -n 1 arguments)" = "$PWD/test prefix"
        test "$(sed -n '2p' arguments)" = "$PWD/opt/darling-$runtime/libexec/darling"
        grep -Fxq 'DISPLAY=:99' arguments
        grep -Fxq "XAUTHORITY=$XAUTHORITY" arguments
        test "$(tail -n 2 arguments)" = "$(printf '%s\n' /usr/bin/open "/Applications/Microsoft $name.app")"
        run_launcher 17 "$name" "${options[@]}"
        test "$(tail -n 1 arguments)" = "/Applications/Microsoft $name.app/Contents/MacOS/Microsoft $name"
        run_launcher 17 "$name" "${options[@]}" --open-running -- '演示 #1.pptx'
        test "$(head -n 1 arguments)" = "$PWD/test prefix"
        test "$(sed -n '2p' arguments)" = "$PWD/opt/darling-$runtime/libexec/darling"
        test "$(tail -n 3 arguments)" = "$(printf '%s\n' "/Volumes/SystemRoot$PWD/tests/build/open_running" \
            "/Applications/Microsoft $name.app" "/Volumes/SystemRoot$PWD/演示 #1.pptx")"
        run_launcher 17 "$name" "${options[@]}" --open-running -- "/Users/guest/guest file.pptx"
        test "$(tail -n 1 arguments)" = "/Users/guest/guest file.pptx"
        run_launcher 17 "$name" "${options[@]}" -- '演示 #1.pptx'
        test "$(tail -n 2 arguments)" = "$(printf '%s\n' "/Applications/Microsoft $name.app/Contents/MacOS/Microsoft $name" \
            "/Volumes/SystemRoot$PWD/演示 #1.pptx")"
    done
done
echo "PASS desktop reopen and open-running"
