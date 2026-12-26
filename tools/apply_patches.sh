#!/usr/bin/env bash
# Apply or verify MSOffice4Linux patch series against an upstream Darling checkout.
#
# Usage:
#   tools/apply_patches.sh <darling_dir> [--check]
#
# In --check mode, creates temporary detached checkouts via `git apply --check`
# against each component's recorded M0 baseline SHA (read-only; does not modify
# HEAD or working files in <darling_dir>).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
PATCH_ROOT="$ROOT/patches"

if [ $# -lt 1 ] || [ "$1" = "-h" ] || [ "$1" = "--help" ]; then
    sed -n '2,9p' "$0"
    exit 0
fi

DARLING_DIR="$(cd "$1" && pwd)"
CHECK_ONLY=0
shift
while [ $# -gt 0 ]; do
    case "$1" in
        --check) CHECK_ONLY=1; shift ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done

COMPONENTS=(
    "darling:.:9d3e7fc337a4533cb6337d222e682cbb32b81914"
    "cocotron:src/external/cocotron:2fb1598630608a4f25a621e1ba874b7f26c6324a"
    "corefoundation:src/external/corefoundation:9564df47895561b4f7123f3ce811ea8b86a45643"
    "foundation:src/external/foundation:58057aefa3e815a5d6c977bccb039cb2c386c57b"
    "cfnetwork:src/external/cfnetwork:8ea2501dafdac2e26b1615560d0b8bfa4efb1543"
    "objc4:src/external/objc4:284fe58b2355b71f8e20dd9d5576ec147f9e16f3"
    "xnu:src/external/xnu:3dbd1bfc9e060655b6afb3a2471accc6cbf44d30"
    "security:src/external/security:5e4f4b44e71a1c298ea1cfe90b61f3ddf96e42ed"
)

for spec in "${COMPONENTS[@]}"; do
    IFS=':' read -r name rel base <<< "$spec"
    repo="$DARLING_DIR/$rel"
    pdir="$PATCH_ROOT/$name"
    if [ ! -d "$repo/.git" ] && [ ! -f "$repo/.git" ]; then
        echo "ERROR: repo not found: $repo" >&2
        exit 1
    fi
    mapfile -t patches < <(find "$pdir" -maxdepth 1 -name '*.patch' | sort)
    if [ "${#patches[@]}" -eq 0 ]; then
        echo "SKIP $name (no patches)"
        continue
    fi

    if [ "$CHECK_ONLY" -eq 1 ]; then
        tmp="$(mktemp -d)"
        git -C "$repo" worktree add --detach "$tmp" "$base" >/dev/null 2>&1
        # Replay patches sequentially in the temporary baseline worktree via git am
        if git -C "$tmp" -c user.name="Check" -c user.email="dev@local" am -q "${patches[@]}"; then
            echo "CHECK_OK $name (${#patches[@]} patches from ${base:0:12})"
            git -C "$repo" worktree remove --force "$tmp" >/dev/null 2>&1
        else
            echo "CHECK_FAIL $name" >&2
            git -C "$tmp" am --abort >/dev/null 2>&1 || true
            git -C "$repo" worktree remove --force "$tmp" >/dev/null 2>&1
            exit 1
        fi
    else
        echo "APPLY $name (${#patches[@]} patches onto ${base:0:12})"
        git -C "$repo" checkout -q -B darlingoffice-patched "$base"
        git -C "$repo" -c user.name="DarlingOffice Contributor" -c user.email="dev@local" am -q "${patches[@]}"
    fi
done

echo "ALL_PATCHES_$([ "$CHECK_ONLY" -eq 1 ] && echo CHECKED || echo APPLIED)"
