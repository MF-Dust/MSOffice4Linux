#!/usr/bin/env bash
# Launch Microsoft Word / Excel / PowerPoint on a real KDE Plasma (X11/XWayland)
# desktop via MSOffice4Linux without modifying host packages or environment.
#
# Usage:
#   tools/run_office_desktop.sh [word|excel|powerpoint] [options] [-- <doc_path>]
#
# Options:
#   --prefix <dir>   Darling prefix (default: <repo>/dprefix-m7)
#   --slim           Use opt/darling-slim instead of opt/darling-m2
#   --im <name>      Override XMODIFIERS @im= value (default: inherit host)
#   --locale <loc>   Override LANG / LC_CTYPE (default: inherit host, fallback zh_CN.UTF-8)
#   --reopen         Ask Launch Services to reopen the app or start it if absent (no document)
#   --open-running   Send one document to the only running instance in the prefix
#   --capture-crash  Load the M3 crash collector and print a new private log path
#   --dry-run        Print resolved environment and command without launching
#   --kill           Terminate the selected Office app inside the prefix and exit
#   -h, --help       Show this help text
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP_KEY="${1:-word}"
if [ "$APP_KEY" = "-h" ] || [ "$APP_KEY" = "--help" ]; then
    sed -n '2,/^#   -h/p' "$0"
    exit 0
fi
shift || true

PREFIX="$ROOT/dprefix-m7"
RUNTIME="$ROOT/opt/darling-m2"
IM_OVERRIDE=""
LOCALE_OVERRIDE=""
REOPEN=0
OPEN_RUNNING=0
CAPTURE_CRASH=0
DRY_RUN=0
DO_KILL=0
DOC_PATH=""

while [ $# -gt 0 ]; do
    case "$1" in
        --prefix) PREFIX="$2"; shift 2 ;;
        --slim) RUNTIME="$ROOT/opt/darling-slim"; shift ;;
        --im) IM_OVERRIDE="$2"; shift 2 ;;
        --locale) LOCALE_OVERRIDE="$2"; shift 2 ;;
        --reopen) REOPEN=1; shift ;;
        --open-running) OPEN_RUNNING=1; shift ;;
        --capture-crash) CAPTURE_CRASH=1; shift ;;
        --dry-run) DRY_RUN=1; shift ;;
        --kill) DO_KILL=1; shift ;;
        --)
            shift
            if [ "$OPEN_RUNNING" -eq 1 ] && { [ -n "$DOC_PATH" ] || [ "$#" -ne 1 ]; }; then
                echo "--open-running requires exactly one document" >&2
                exit 2
            fi
            DOC_PATH="${1:-}"
            break ;;
        -h|--help) sed -n '2,/^#   -h/p' "$0"; exit 0 ;;
        *)
            if [ -z "$DOC_PATH" ]; then
                DOC_PATH="$1"
                shift
            else
                echo "Unknown argument: $1" >&2
                exit 2
            fi
            ;;
    esac
done

case "$APP_KEY" in
    word|Word|WORD) APP_NAME="Microsoft Word" ;;
    excel|Excel|EXCEL) APP_NAME="Microsoft Excel" ;;
    powerpoint|PowerPoint|ppt|PPT) APP_NAME="Microsoft PowerPoint" ;;
    *)
        echo "Unsupported app: $APP_KEY (use word, excel, or powerpoint)" >&2
        exit 2
        ;;
esac

if [ ! -d "$RUNTIME/libexec/darling" ]; then
    echo "Runtime not found: $RUNTIME" >&2
    exit 1
fi
if [ ! -d "$PREFIX" ]; then
    echo "Prefix not found: $PREFIX" >&2
    exit 1
fi

export DARLING_ROOT="$RUNTIME/libexec/darling"
export PATH="$RUNTIME/bin:$ROOT/upstream/third-party/bin:$PATH"
export DARLING_ROOTLESS=1
export DARLING_DISABLE_PTRAUTH=1
export DPREFIX="$PREFIX"
export DARLING_APPKIT_BACKEND="${DARLING_APPKIT_BACKEND:-x11}"

# Inherit host desktop display & authority cleanly
export DISPLAY="${DISPLAY:-:0}"
if [ -z "${XAUTHORITY:-}" ]; then
    cand="$(find "/run/user/$(id -u)" -maxdepth 1 -name 'xauth_*' 2>/dev/null | head -n1 || true)"
    [ -n "$cand" ] && export XAUTHORITY="$cand"
fi

# Inherit UTF-8 locale and XIM modifiers for Chinese input (Fcitx5 / IBus)
if [ -n "$LOCALE_OVERRIDE" ]; then
    export LANG="$LOCALE_OVERRIDE"
    export LC_CTYPE="$LOCALE_OVERRIDE"
else
    export LANG="${LANG:-zh_CN.UTF-8}"
    export LC_CTYPE="${LC_CTYPE:-$LANG}"
fi

if [ -n "$IM_OVERRIDE" ]; then
    export XMODIFIERS="@im=$IM_OVERRIDE"
elif [ -z "${XMODIFIERS:-}" ]; then
    if pgrep -x fcitx5 >/dev/null 2>&1 || pgrep -x fcitx >/dev/null 2>&1; then
        export XMODIFIERS="@im=fcitx"
    elif pgrep -x ibus-daemon >/dev/null 2>&1; then
        export XMODIFIERS="@im=ibus"
    else
        export XMODIFIERS="@im=none"
    fi
fi

if [ "$OPEN_RUNNING" -eq 1 ] && { [ "$REOPEN" -eq 1 ] || [ "$DO_KILL" -eq 1 ] || [ "$CAPTURE_CRASH" -eq 1 ] || [ -z "$DOC_PATH" ]; }; then
    echo "--open-running requires one document and cannot be combined with --reopen, --kill or --capture-crash" >&2
    exit 2
fi
if [ "$REOPEN" -eq 1 ] && { [ "$DO_KILL" -eq 1 ] || [ "$CAPTURE_CRASH" -eq 1 ] || [ -n "$DOC_PATH" ]; }; then
    echo "--reopen cannot be combined with --kill, --capture-crash or a document" >&2
    exit 2
fi
if [ $DO_KILL -eq 1 ] && [ $CAPTURE_CRASH -eq 1 ]; then
    echo "--capture-crash cannot be used with --kill" >&2
    exit 2
fi
if [ $DO_KILL -eq 1 ]; then
    timeout -s KILL 8 darling shell /usr/bin/killall -9 "$APP_NAME" </dev/null >/dev/null 2>&1 || true
    echo "Stopped $APP_NAME in $PREFIX"
    exit 0
fi

GUEST_BUNDLE="/Applications/$APP_NAME.app"
GUEST_DOC=""
if [ -n "$DOC_PATH" ]; then
    if [ -e "$DOC_PATH" ]; then
        ABS_DOC="$(realpath "$DOC_PATH")"
        GUEST_DOC="/Volumes/SystemRoot$ABS_DOC"
    else
        GUEST_DOC="$DOC_PATH"
    fi
fi

CMD=(darling shell env
    "DISPLAY=$DISPLAY"
    "DARLING_APPKIT_BACKEND=$DARLING_APPKIT_BACKEND"
    "LANG=$LANG"
    "LC_CTYPE=$LC_CTYPE"
    "XMODIFIERS=$XMODIFIERS")
[ -n "${XAUTHORITY:-}" ] && CMD+=("XAUTHORITY=$XAUTHORITY")
[ -n "${GTK_IM_MODULE:-}" ] && CMD+=("GTK_IM_MODULE=$GTK_IM_MODULE")
[ -n "${QT_IM_MODULE:-}" ] && CMD+=("QT_IM_MODULE=$QT_IM_MODULE")
if [ $CAPTURE_CRASH -eq 1 ]; then
    HARNESS="$ROOT/tests/build/libm3crash.dylib"
    CRASH_LOG="$ROOT/logs/$APP_KEY-crash-XXXXXX.log"
    if [ $DRY_RUN -eq 0 ]; then
        if [ ! -r "$HARNESS" ]; then
            echo "Missing $HARNESS. See tools/README.md for build instructions." >&2
            exit 1
        fi
        mkdir -p "$ROOT/logs"
        # Reserve a private file before the guest opens it with O_TRUNC.
        CRASH_LOG="$(mktemp "$CRASH_LOG")"
        echo "M3_CRASH_LOG=$CRASH_LOG" >&2
    fi
    CMD+=("DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$HARNESS"
          "M3_CRASH_OUT=/Volumes/SystemRoot$CRASH_LOG")
fi
if [ "$REOPEN" -eq 1 ]; then
    CMD+=(/usr/bin/open "$GUEST_BUNDLE")
elif [ "$OPEN_RUNNING" -eq 1 ]; then
    SENDER="$ROOT/tests/build/open_running"
    if [ "$DRY_RUN" -eq 0 ] && [ ! -x "$SENDER" ]; then
        echo "Missing $SENDER. See tools/README.md for build instructions." >&2
        exit 1
    fi
    CMD+=("/Volumes/SystemRoot$SENDER" "$GUEST_BUNDLE" "$GUEST_DOC")
else
    CMD+=("$GUEST_BUNDLE/Contents/MacOS/$APP_NAME")
    [ -n "$GUEST_DOC" ] && CMD+=("$GUEST_DOC")
fi

if [ $DRY_RUN -eq 1 ]; then
    echo "APP_NAME=$APP_NAME"
    echo "RUNTIME=$RUNTIME"
    echo "PREFIX=$PREFIX"
    echo "DISPLAY=$DISPLAY"
    echo "XAUTHORITY=${XAUTHORITY:-}"
    echo "LANG=$LANG"
    echo "LC_CTYPE=$LC_CTYPE"
    echo "XMODIFIERS=$XMODIFIERS"
    printf 'CMD='
    printf '%q ' "${CMD[@]}"
    echo ""
    exit 0
fi

exec "${CMD[@]}"
