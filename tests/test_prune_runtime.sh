#!/usr/bin/env bash
# A client image list misses launchd services, helpers and guest filesystem links.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
# The pruner uses cp --reflink=always. Stay on the workspace filesystem.
mkdir -p "$ROOT/tests/build"
work=$(mktemp -d "$ROOT/tests/build/prune-XXXXXX")
trap 'rm -rf "$work"' EXIT
src=$work/source/libexec/darling
dst=$work/slim/libexec/darling
plist=System/Library/LaunchDaemons/com.apple.diskarbitrationd.plist
daemon=usr/libexec/diskarbitrationd
helper=usr/libexec/darling-webview-gtk
mkdir -p "$src/System/Library/LaunchDaemons" "$src/usr/libexec" "$src/usr/share"
cat > "$src/$plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
    <key>Label</key><string>com.apple.diskarbitrationd</string>
    <key>ProgramArguments</key><array><string>/usr/libexec/diskarbitrationd</string></array>
</dict></plist>
PLIST
printf '#!/bin/sh\nexit 0\n' > "$src/$daemon"
chmod +x "$src/$daemon"
cp "$src/$daemon" "$src/$helper"
touch "$src/usr/libexec/unused"

# The targets only resolve inside the guest. Match the exact paths, not siblings.
for path in dev usr/share/zoneinfo; do
    ln -s "/Volumes/SystemRoot/$path" "$src/$path"
    ln -s "/Volumes/SystemRoot/$path" "$src/$path.old"
done

python3 "$ROOT/tools/prune_runtime.py" --source "$work/source" --output "$work/slim" --apply
cmp "$src/$plist" "$dst/$plist"
cmp "$src/$daemon" "$dst/$daemon"
test -x "$dst/$daemon"
cmp "$src/$helper" "$dst/$helper"
test -x "$dst/$helper"
test -f "$src/usr/libexec/unused"
test ! -e "$dst/usr/libexec/unused"
for path in dev usr/share/zoneinfo; do
    test "$(readlink "$dst/$path")" = "/Volumes/SystemRoot/$path"
    test ! -L "$dst/$path.old"
done
echo "PRUNE_RUNTIME_TEST_OK"
