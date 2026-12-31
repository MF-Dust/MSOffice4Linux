#!/usr/bin/env bash
# Unified flat high-speed regression runner for MSOffice4Linux (M0 through M10+).
#
# Modes:
#   --compat          Native Linux Mach-O runner and C APIs (no Darling or Office)
#   --fast  (default) Warm-container M0-M10+ guest tests + loginkeychain + hostcerts
#                     + 3-app fast startup smoke (target: < 40s wall clock)
#   --full            --fast + Mach-O static scans + M1/M2 diff + opt/darling-slim smoke
#   --soak            Word 10x open .docx + PowerPoint 10x launch stress test
#
# Optional flags:
#   --rebuild         Force recompiling guest test binaries or the native runner
set -uo pipefail

MODE=fast
REBUILD=0
for arg in "$@"; do
    case "$arg" in
        --compat) MODE=compat ;;
        --fast) MODE=fast ;;
        --full) MODE=full ;;
        --soak) MODE=soak ;;
        --rebuild) REBUILD=1 ;;
        -h|--help)
            sed -n '2,/^#   --rebuild/p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 2
            ;;
    esac
done

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [ "$MODE" = compat ]; then
    args=()
    if [ "$REBUILD" -eq 1 ]; then args+=(-B); fi
    exec bash "$ROOT/tests/test_compat.sh" "${args[@]}"
fi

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
export XMODIFIERS=@im=none

PREFIX=$ROOT/dprefix-m7
export DPREFIX=$PREFIX
SLIM_ROOT=$ROOT/opt/darling-slim
SLIM_PREFIX=$ROOT/dprefix-slim
SAMPLES=$ROOT/samples/m5
BIN=$ROOT/tests/build
LOGS=$ROOT/logs/m5/$MODE
mkdir -p "$BIN" "$LOGS"

SUMMARY=$LOGS/run-summary.tsv
printf 'test\tstatus\tdetail\n' > "$SUMMARY"
FAILS=0
T0=$EPOCHREALTIME

note() {
    printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$SUMMARY"
    printf '[%s] %s: %s\n' "$1" "$2" "$3"
    [ "$2" = FAIL ] && FAILS=$((FAILS + 1))
}

fmt_delta() {
    awk -v s="$1" -v e="$2" 'BEGIN { printf "%.1fs", e - s }'
}

elapsed() {
    fmt_delta "$T0" "$EPOCHREALTIME"
}

# Wait until X11 maps a window matching optional regex (single Python process).
# Usage: wait_for_window <pid> <max_seconds> <win_log> [title_regex]
wait_for_window() {
    local pid=$1 max_s=$2 wlog=$3 regex=${4:-}
    if [ -n "$regex" ]; then
        python3 "$ROOT/tools/x11_list_windows.py" :98 --wait-mapped "$max_s" --pid "$pid" --regex "$regex" > "$wlog" 2>&1
    else
        python3 "$ROOT/tools/x11_list_windows.py" :98 --wait-mapped "$max_s" --pid "$pid" > "$wlog" 2>&1
    fi
}

# Gracefully/fast kill a process tree started in our background subshell.
stop_proc() {
    local pid=$1
    pkill -KILL -P "$pid" 2>/dev/null || true
    kill -KILL "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
}

# Terminate a specific guest Office app inside the current Darling container
# without tearing down the warm container, and wait for its X11 windows to clear.
stop_guest_app() {
    local app=$1 pid=$2 doc=${3:-}
    timeout -s KILL 8 darling shell /usr/bin/killall -9 "$app" </dev/null >/dev/null 2>&1 || true
    stop_proc "$pid"
    python3 "$ROOT/tools/x11_list_windows.py" :98 --wait-clear 1.5 --interval 0.1 >/dev/null 2>&1 || true
    if [ -n "$doc" ]; then
        rm -f "$(dirname "$doc")/~\$$(basename "$doc")" 2>/dev/null || true
    fi
}

ensure_xvfb() {
    for p in $(pgrep -f '^Xvfb :98 ' 2>/dev/null || true); do kill "$p" 2>/dev/null || true; done
    Xvfb :98 -screen 0 1280x800x24 -nolisten tcp > "$LOGS/xvfb.txt" 2>&1 &
    XVFB_PID=$!
    trap 'kill $XVFB_PID 2>/dev/null || true; timeout -s KILL 10 darling shutdown >/dev/null 2>&1 || true' EXIT
    sleep 0.6
}

# Compile a guest binary only if missing, --rebuild, or source is newer than binary.
compile_if_needed() {
    local name=$1 src=$2; shift 2
    local out=$BIN/$name
    if [ $REBUILD -eq 0 ] && [ -x "$out" ] && [ "$out" -nt "$src" ]; then
        return 0
    fi
    "$GUEST_CC" -o "$out" "$src" "$@" > "$LOGS/compile-$name.txt" 2>&1
    local rc=$?
    if [ $rc -ne 0 ]; then
        note "compile_$name" FAIL "rc=$rc log=$LOGS/compile-$name.txt"
        tail -10 "$LOGS/compile-$name.txt"
    fi
    return $rc
}

# Give /usr/bin/open a real application bundle to find in Launch Services.
build_document_receiver() {
    local contents="$BIN/Document Receiver.app/Contents"
    compile_if_needed application_open_documents_test "$ROOT/tests/guest/application_open_documents_test.m" \
        -framework AppKit -framework Foundation -framework CoreServices -Wl,-sdk_version,10.15 || return 1
    mkdir -p "$contents/MacOS" || return 1
    cp "$BIN/application_open_documents_test" "$contents/MacOS/DocumentReceiver" || return 1
    printf 'first document\n' > "$BIN/文档 #1.txt" || return 1
    printf 'second document\n' > "$BIN/文档 #2.txt" || return 1
    cat > "$contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>org.msoffice4linux.tests.document-receiver</string>
<key>CFBundleName</key><string>Document Receiver</string>
<key>CFBundleExecutable</key><string>DocumentReceiver</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleVersion</key><string>1</string>
</dict></plist>
PLIST
}

run_warm_tests() {
    echo "== Compile M0-M10+ guest tests (incremental, parallel) =="
    local t_comp=$EPOCHREALTIME
    local pids=()
    compile_if_needed hello "$ROOT/tests/guest/hello.c" -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed foundation "$ROOT/tests/guest/foundation_test.m" -framework Foundation -fobjc-arc -fblocks -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed objc_runtime_test "$ROOT/tests/guest/objc_runtime_test.m" -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed appkit_window_test "$ROOT/tests/guest/appkit_window_test.m" -framework AppKit -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed nib_owner_awake_test "$ROOT/tests/guest/nib_owner_awake_test.m" -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed application_reopen_test "$ROOT/tests/guest/application_reopen_test.m" -framework AppKit -framework Foundation -framework CoreServices -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed ae_file_coercion_test "$ROOT/tests/guest/ae_file_coercion_test.m" -fobjc-arc -framework AppKit -framework Foundation -framework CoreServices -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed document_controller_completion_test "$ROOT/tests/guest/document_controller_completion_test.m" -fobjc-arc -fblocks -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    build_document_receiver & pids+=($!)
    compile_if_needed open_running "$ROOT/tools/open_running.m" -framework AppKit -framework Foundation -framework CoreServices -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed modal_taskbar_test "$ROOT/tests/guest/modal_taskbar_test.m" -framework AppKit -framework Foundation -idirafter /usr/include -L"$DARLING_ROOT/usr/lib/native" -lX11 -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed framework_smoke "$ROOT/tests/guest/framework_smoke.m" -framework Foundation -framework AppKit -framework CoreFoundation -framework CoreGraphics -framework CoreText -framework QuartzCore -framework Security -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed jsc_test "$ROOT/tests/guest/jsc_test.c" -framework JavaScriptCore -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed coretext_font_names_test "$ROOT/tests/guest/coretext_font_names_test.m" -framework CoreText -framework CoreFoundation -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed coreimage_constants_test "$ROOT/tests/guest/coreimage_constants_test.m" -framework CoreImage -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed coregraphics_pdf_keys_test "$ROOT/tests/guest/coregraphics_pdf_keys_test.m" -framework CoreGraphics -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed addressbook_c_api_test "$ROOT/tests/guest/addressbook_c_api_test.m" -framework AddressBook -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed coremedia_textmarkup_test "$ROOT/tests/guest/coremedia_textmarkup_test.c" -framework CoreMedia -framework CoreFoundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed avfoundation_media_constants_test "$ROOT/tests/guest/avfoundation_media_constants_test.m" -framework AVFoundation -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed nsfontcollection_coretext_test "$ROOT/tests/guest/nsfontcollection_coretext_test.m" -framework AppKit -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed coreservices_symbols_test "$ROOT/tests/guest/coreservices_symbols_test.c" -framework CoreServices -framework CoreFoundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed cf_boundpair_url_test "$ROOT/tests/guest/cf_boundpair_url_test.c" -framework CoreFoundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed libm3crash.dylib "$ROOT/tests/m3/crash_harness.mm" -g -dynamiclib -fobjc-arc -framework Foundation -D_XOPEN_SOURCE=600 -lc++ -lc++abi -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed crash_selftest "$ROOT/tests/m3/crash_selftest.mm" -g -framework Foundation -fobjc-arc -D_XOPEN_SOURCE=600 -lc++ -lc++abi -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed tagged_pointer_atom_test "$ROOT/tests/m3/tagged_pointer_atom_test.m" -g -framework Foundation -Wl,-sdk_version,10.13 & pids+=($!)
    compile_if_needed launchservices_schema_test "$ROOT/tests/m3/launchservices_schema_test.c" -g -lsqlite3 -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed cfhttp_remove_test "$ROOT/tests/m3/cfhttp_remove_test.c" -g -framework CoreFoundation -framework CFNetwork -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed cert_anchor_trust_test "$ROOT/tests/m3/cert_anchor_trust_test.c" -g -framework CoreFoundation -framework Security -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed keychain_test "$ROOT/tests/m4/keychain_test.c" -g -framework Security -framework CoreFoundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed vimage_ops_test "$ROOT/tests/m4/vimage_ops_test.c" -g -framework Accelerate -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed appkit_m4_test "$ROOT/tests/m4/appkit_m4_test.m" -g -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed nsdrawparts_test "$ROOT/tests/m4/nsdrawparts_test.m" -g -framework AppKit -framework Foundation -fobjc-arc -fblocks -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed constant_color_uaf_test "$ROOT/tests/m4_5/constant_color_uaf_test.m" -g -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed gstate_copy_test "$ROOT/tests/m4_5/gstate_copy_test.m" -g -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed cfcalendar_mt_test "$ROOT/tests/m5/cfcalendar_mt_test.m" -g -framework CoreFoundation -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed fontconfig_mt_test "$ROOT/tests/m5/fontconfig_mt_test.m" -g -framework AppKit -framework CoreText -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed xim_text_input_test "$ROOT/tests/m6/xim_text_input_test.m" -g -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed webkit_smoke_test "$ROOT/tests/m6/webkit_smoke_test.m" -g -framework AppKit -framework WebKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed webkit_delegate_queue_test "$ROOT/tests/m7/webkit_delegate_queue_test.m" -g -framework AppKit -framework QuartzCore -framework WebKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed madvise_dontneed_test "$ROOT/tests/m8/madvise_dontneed_test.c" -g -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed wv_cache_heap_test "$ROOT/tests/m8/wv_cache_heap_test.m" -g -framework AppKit -framework WebKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed nsaccessibility_orientation_test "$ROOT/tests/m8/nsaccessibility_orientation_test.m" -g -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed coretext_font_fallback_test "$ROOT/tests/m9/coretext_font_fallback_test.m" -g -framework CoreText -framework CoreGraphics -framework CoreFoundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed appkit_launch_doc_open_test "$ROOT/tests/m9/appkit_launch_doc_open_test.m" -g -fblocks -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed nsstackview_hugging_test "$ROOT/tests/m9_5/nsstackview_hugging_test.m" -g -framework AppKit -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed nsfilemanager_replace_exdev_test "$ROOT/tests/m9_5/nsfilemanager_replace_exdev_test.m" -g -framework Foundation -fobjc-arc -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed coregraphics_m9_5_test "$ROOT/tests/m9_5/coregraphics_m9_5_test.m" -g -framework CoreGraphics -framework CoreFoundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed o2image_rgbx_test "$ROOT/tests/m9_5/o2image_rgbx_test.m" -g -framework CoreGraphics -framework CoreFoundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed calayer_remove_uaf_test "$ROOT/tests/m9_5/calayer_remove_uaf_test.m" -g -framework QuartzCore -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed assetcatalog_lzvn_test "$ROOT/tests/m9_5/assetcatalog_lzvn_test.m" -g -framework AppKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed ppt_slideshow_fixes_test "$ROOT/tests/m9_5/ppt_slideshow_fixes_test.m" -g -framework AppKit -framework CoreGraphics -framework CoreText -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed window_drag_resize_icon_test "$ROOT/tests/m9_5/window_drag_resize_icon_test.m" -g -framework AppKit -framework CoreGraphics -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed ribbon_shadow_gl_test "$ROOT/tests/m9_5/ribbon_shadow_gl_test.m" -g -framework AppKit -framework CoreGraphics -framework CoreText -framework OpenGL -framework QuartzCore -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed m10_font_enum_cache_test "$ROOT/tests/m10/font_enum_cache_test.m" -g -framework CoreText -framework Foundation & pids+=($!)
    compile_if_needed m10_nsalert_textinput_test "$ROOT/tests/m10/nsalert_textinput_test.m" -g -framework AppKit -framework Foundation & pids+=($!)
    compile_if_needed m10_objc_cache_mt_test "$ROOT/tests/m10/objc_cache_mt_test.m" -g -framework Foundation -lpthread -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed m10_appkit_launch_order_and_rw_test "$ROOT/tests/m10/appkit_launch_order_and_rw_test.m" -g -framework AppKit -framework CoreFoundation -framework Foundation & pids+=($!)
    compile_if_needed m10_app_clean_exit_test "$ROOT/tests/m10/app_clean_exit_test.m" -g -framework AppKit -framework Foundation & pids+=($!)
    compile_if_needed m10_gallery_render_test "$ROOT/tests/m10/gallery_render_test.m" -g -framework AppKit -framework QuartzCore -framework CoreGraphics -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed m10p_perf_correctness_test "$ROOT/tests/m10p/perf_correctness_test.m" -g -I"$ROOT/upstream/darling/src/external/cocotron/Onyx2D/include" -F"$DARLING_ROOT/System/Library/PrivateFrameworks" -framework AppKit -framework CoreGraphics -framework CoreText -framework Foundation -framework Onyx2D -Wl,-sdk_version,10.15 & pids+=($!)
    compile_if_needed m11_native_webview_test "$ROOT/tests/m11/native_webview_test.m" -g -fblocks -framework AppKit -framework WebKit -framework Foundation -Wl,-sdk_version,10.15 & pids+=($!)

    local comp_fails=0
    for p in "${pids[@]}"; do wait "$p" || comp_fails=$((comp_fails + 1)); done
    note compile_all_guests "$([ $comp_fails -eq 0 ] && echo PASS || echo FAIL)" \
        "count=${#pids[@]} fails=$comp_fails elapsed=$(fmt_delta "$t_comp" "$EPOCHREALTIME")"

    echo "== Boot ONE warm Darling container and run all M0-M10+ guest tests =="
    export DPREFIX=$PREFIX
    local t_warm=$EPOCHREALTIME
    local GBIN=/Volumes/SystemRoot$BIN
    local GLOGS=/Volumes/SystemRoot$LOGS

    # Ensure container is booted once (and check loginkeychain agent)
    timeout -s KILL 25 darling shell /bin/echo warm-ok </dev/null > "$LOGS/warm-boot.txt" 2>&1 || true

    # Execute ALL guest unit tests inside ONE single darling shell invocation!
    timeout -s KILL 120 darling shell /bin/sh -s -- "$GBIN" "$GLOGS" <<'GUEST_EOF' > "$LOGS/warm-suite.txt" 2>&1
GBIN="$1"
GLOGS="$2"
export DISPLAY=:98
export DARLING_APPKIT_BACKEND=x11
export XMODIFIERS=@im=none

run_one() {
    name="$1"; shift
    "$@" </dev/null > "$GLOGS/run-$name.txt" 2>&1
    rc=$?
    ok=PASS
    [ $rc -ne 0 ] && ok=FAIL
    if grep -q 'fails=' "$GLOGS/run-$name.txt"; then
        grep -q 'fails=0' "$GLOGS/run-$name.txt" || ok=FAIL
    fi
    if grep -q 'TEST_FAIL' "$GLOGS/run-$name.txt"; then ok=FAIL; fi
    echo "RESULT|$name|$ok|rc=$rc"
}

run_one m0_hello "$GBIN/hello"
run_one m0_echo /bin/echo "M5_WARM_OK"
run_one m0_foundation "$GBIN/foundation"
run_one m0_objc "$GBIN/objc_runtime_test"
run_one m0_smoke "$GBIN/framework_smoke"
run_one m0_appkit env M0_HOLD=1 "$GBIN/appkit_window_test"
run_one nib_owner_awake "$GBIN/nib_owner_awake_test"
run_one application_reopen "$GBIN/application_reopen_test"
run_one ae_file_coercion "$GBIN/ae_file_coercion_test" --appkit
run_one document_controller_completion "$GBIN/document_controller_completion_test"
receiver="$GBIN/Document Receiver.app/Contents"
run_one application_open_documents "$receiver/MacOS/DocumentReceiver" "$receiver/Info.plist"
run_one application_open_running env TEST_OPEN_RUNNING_HELPER="$GBIN/open_running" "$receiver/MacOS/DocumentReceiver" "$receiver/Info.plist"
run_one application_modal_launch env TEST_OPEN_RUNNING_HELPER="$GBIN/open_running" "$receiver/MacOS/DocumentReceiver" --modal-launch
run_one application_modal_handler env TEST_OPEN_RUNNING_HELPER="$GBIN/open_running" "$receiver/MacOS/DocumentReceiver" --modal-handler
run_one application_modal_running env TEST_OPEN_RUNNING_HELPER="$GBIN/open_running" "$receiver/MacOS/DocumentReceiver" --modal-running
run_one modal_taskbar "$GBIN/modal_taskbar_test"
run_one m2_jsc "$GBIN/jsc_test"
run_one m2_coretext "$GBIN/coretext_font_names_test"
run_one m2_coreimage "$GBIN/coreimage_constants_test"
run_one m2_cgpdf_keys "$GBIN/coregraphics_pdf_keys_test"
run_one m2_addressbook "$GBIN/addressbook_c_api_test"
run_one m2_coremedia "$GBIN/coremedia_textmarkup_test"
run_one m2_avfoundation "$GBIN/avfoundation_media_constants_test"
run_one m2_nsfontcollection "$GBIN/nsfontcollection_coretext_test"
run_one m2_coreservices "$GBIN/coreservices_symbols_test"
run_one m2_cf_boundpair "$GBIN/cf_boundpair_url_test"
run_one m3_tagged_pointer "$GBIN/tagged_pointer_atom_test"
run_one m3_launchservices "$GBIN/launchservices_schema_test"
run_one m3_cfhttp_remove "$GBIN/cfhttp_remove_test"
run_one m3_cert_anchor "$GBIN/cert_anchor_trust_test"
run_one m4_keychain "$GBIN/keychain_test"
run_one m4_vimage "$GBIN/vimage_ops_test"
run_one m4_appkit "$GBIN/appkit_m4_test"
run_one m4_nsdrawparts "$GBIN/nsdrawparts_test"
run_one m4_5_constant_color "$GBIN/constant_color_uaf_test"
run_one m4_5_gstate_copy "$GBIN/gstate_copy_test"
run_one m5_cfcalendar_mt "$GBIN/cfcalendar_mt_test"
run_one m5_fontconfig_mt "$GBIN/fontconfig_mt_test"
run_one m6_xim_text_input "$GBIN/xim_text_input_test"
run_one m6_webkit_smoke "$GBIN/webkit_smoke_test"
run_one m7_webkit_delegate_queue "$GBIN/webkit_delegate_queue_test"
run_one m8_madvise_dontneed "$GBIN/madvise_dontneed_test"
run_one m8_wv_cache_heap "$GBIN/wv_cache_heap_test"
run_one m8_nsaccessibility_orientation "$GBIN/nsaccessibility_orientation_test"
run_one m9_coretext_font_fallback "$GBIN/coretext_font_fallback_test"
run_one m9_appkit_launch_doc_open "$GBIN/appkit_launch_doc_open_test"
run_one m9_5_nsstackview_hugging "$GBIN/nsstackview_hugging_test"
run_one m9_5_nsfilemanager_replace_exdev "$GBIN/nsfilemanager_replace_exdev_test"
run_one m9_5_coregraphics "$GBIN/coregraphics_m9_5_test"
run_one m9_5_o2image_rgbx "$GBIN/o2image_rgbx_test"
run_one m9_5_calayer_remove_uaf "$GBIN/calayer_remove_uaf_test"
run_one m9_5_assetcatalog_lzvn "$GBIN/assetcatalog_lzvn_test"
run_one m9_5_ppt_slideshow_fixes "$GBIN/ppt_slideshow_fixes_test"
run_one m9_5_window_drag_resize_icon "$GBIN/window_drag_resize_icon_test"
run_one m9_5_ribbon_shadow_gl "$GBIN/ribbon_shadow_gl_test"
run_one m10_font_enum_cache "$GBIN/m10_font_enum_cache_test"
run_one m10_nsalert_textinput "$GBIN/m10_nsalert_textinput_test"
run_one m10_objc_cache_mt "$GBIN/m10_objc_cache_mt_test"
run_one m10_appkit_launch_order_and_rw "$GBIN/m10_appkit_launch_order_and_rw_test"
run_one m10_app_clean_exit "$GBIN/m10_app_clean_exit_test"
run_one m10_gallery_render "$GBIN/m10_gallery_render_test"
run_one m10p_perf_correctness "$GBIN/m10p_perf_correctness_test"
run_one m11_native_webview "$GBIN/m11_native_webview_test"

# M3 crash harness selftests (inside the same warm container!)
for st in segv bus abort ill objc cpp; do
    out="$GLOGS/selftest-$st.log"
    rm -f "$out"
    DYLD_INSERT_LIBRARIES="$GBIN/libm3crash.dylib" M3_CRASH_OUT="$out" "$GBIN/crash_selftest" "$st" </dev/null > "$GLOGS/selftest-$st.stdout" 2>&1
    src=$?
    ok=FAIL
    if [ -s "$out" ] && grep -q 'M3_CRASH_HARNESS_REPORT v1' "$out"; then
        ok=PASS
    fi
    echo "RESULT|selftest_$st|$ok|rc=$src"
done

# Check loginkeychain agent loaded
/bin/launchctl list > "$GLOGS/launchctl-list.txt" 2>&1
lk=FAIL
grep -q 'org.darlinghq.loginkeychain' "$GLOGS/launchctl-list.txt" && lk=PASS
echo "RESULT|m4_loginkeychain_agent|$lk|loaded=$([ $lk = PASS ] && echo 1 || echo 0)"
GUEST_EOF

    # Parse warm results
    local warm_total=0 warm_fails=0
    while IFS='|' read -r tag name status detail; do
        [ "$tag" = "RESULT" ] || continue
        warm_total=$((warm_total + 1))
        [ "$status" = FAIL ] && warm_fails=$((warm_fails + 1))
        note "guest_$name" "$status" "$detail"
    done < "$LOGS/warm-suite.txt"
    echo "Warm suite: $warm_total checks, $warm_fails fails in $(fmt_delta "$t_warm" "$EPOCHREALTIME")"
    if [ $warm_total -eq 0 ]; then
        note warm_suite FAIL "no results produced; see $LOGS/warm-suite.txt"
    fi
    # Verify symbolization of segv selftest on host
    if [ -s "$LOGS/selftest-segv.log" ]; then
        python3 "$ROOT/tools/m3_symbolize.py" "$LOGS/selftest-segv.log" --prefix "$PREFIX" --darling-root "$DARLING_ROOT" \
            > "$LOGS/selftest-segv.sym.txt" 2>&1
        local sym_ok=FAIL
        grep -q 'segv_inner' "$LOGS/selftest-segv.sym.txt" && sym_ok=PASS
        note selftest_segv_symbolize "$sym_ok" "log=$LOGS/selftest-segv.sym.txt"
    fi
}

run_app_smoke() {
    local key=$1 app=$2 doc=$3 title_re=$4 max_s=$5
    local clog="$LOGS/smoke-$key-crash.log"
    local rlog="$LOGS/smoke-$key-run.txt"
    local wlog="$LOGS/smoke-$key-windows.txt"
    local png="$LOGS/smoke-$key.png"
    rm -f "$clog" "$rlog" "$wlog" "$png"
    local t_app=$EPOCHREALTIME
    local doc_use=""
    if [ -n "$doc" ]; then
        local ext="${doc##*.}"
        doc_use="$LOGS/smoke-$key.$ext"
        cp -f "$doc" "$doc_use"
    fi
    if [ -n "$doc_use" ]; then
        (darling shell env DPREFIX="$PREFIX" DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
            DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$BIN/libm3crash.dylib \
            M3_CRASH_OUT=/Volumes/SystemRoot$clog \
            "/Applications/$app.app/Contents/MacOS/$app" \
            "/Volumes/SystemRoot$doc_use" </dev/null > "$rlog" 2>&1) &
    else
        (darling shell env DPREFIX="$PREFIX" DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
            DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$BIN/libm3crash.dylib \
            M3_CRASH_OUT=/Volumes/SystemRoot$clog \
            "/Applications/$app.app/Contents/MacOS/$app" </dev/null > "$rlog" 2>&1) &
    fi
    local pid=$!
    wait_for_window "$pid" "$max_s" "$wlog" "$title_re"
    local wrc=$?
    local win=0
    [ $wrc -eq 0 ] && win=1
    if [ $win -eq 1 ]; then
        sleep 0.6
        ffmpeg -hide_banner -loglevel error -f x11grab -video_size 1280x800 -i :98 -frames:v 1 -y "$png" >/dev/null 2>&1 || true
    fi
    stop_guest_app "$app" "$pid" "$doc"
    local crashed=0
    if [ -s "$clog" ] && grep -qE '^=== (CRASH_SIGNAL|UNCAUGHT_OBJECTIVE_C_EXCEPTION|CXX_TERMINATE) ===' "$clog"; then
        crashed=1
    fi
    local dt
    dt=$(fmt_delta "$t_app" "$EPOCHREALTIME")
    note "smoke_$key" "$([ $win -eq 1 ] && [ $crashed -eq 0 ] && echo PASS || echo FAIL)" \
        "window=$win crash=$crashed time=$dt png=$png"
}

run_full_extras() {
    echo "== Full mode: static Mach-O scans, M1/M2 diff, opt/darling-slim smoke =="
    bash "$ROOT/tests/test_macho_scan.sh" > "$LOGS/m0-test-macho-scan.txt" 2>&1
    note m0_test_macho_scan "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "tests/test_macho_scan.sh"
    bash "$ROOT/tests/test_macho_scan_m1.sh" > "$LOGS/m1-test-macho-scan.txt" 2>&1
    note m1_test_macho_scan "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "tests/test_macho_scan_m1.sh"
    python3 "$ROOT/tools/m2_jsc_verify.py" --root "$DARLING_ROOT" --json "$LOGS/jsc-verify.json" > "$LOGS/jsc-verify.txt" 2>&1
    note jsc_framework_verify "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "$LOGS/jsc-verify.txt"

    (python3 "$ROOT/tools/macho_scan.py" "$ROOT/samples/office2016/installed/Applications/Microsoft Word.app" --arch x86_64 --darling-root "$DARLING_ROOT" --json "$LOGS/20-scan-word.json" --tsv "$LOGS/20-scan-word.tsv" --tsv-libraries "$LOGS/20-scan-word-libs.tsv" > "$LOGS/20-scan-word.txt" 2>&1; echo "RC=$?" >> "$LOGS/20-scan-word.txt") &
    local P1=$!
    (python3 "$ROOT/tools/macho_scan.py" "$ROOT/samples/office2016/installed/Applications/Microsoft Excel.app" --arch x86_64 --darling-root "$DARLING_ROOT" --json "$LOGS/21-scan-excel.json" --tsv "$LOGS/21-scan-excel.tsv" --tsv-libraries "$LOGS/21-scan-excel-libs.tsv" > "$LOGS/21-scan-excel.txt" 2>&1; echo "RC=$?" >> "$LOGS/21-scan-excel.txt") &
    local P2=$!
    (python3 "$ROOT/tools/macho_scan.py" "$ROOT/samples/office2016/installed/Applications/Microsoft PowerPoint.app" --arch x86_64 --darling-root "$DARLING_ROOT" --json "$LOGS/22-scan-powerpoint.json" --tsv "$LOGS/22-scan-powerpoint.tsv" --tsv-libraries "$LOGS/22-scan-powerpoint-libs.tsv" > "$LOGS/22-scan-powerpoint.txt" 2>&1; echo "RC=$?" >> "$LOGS/22-scan-powerpoint.txt") &
    local P3=$!
    wait $P1 $P2 $P3
    note scan_word "$(grep -q 'RC=0' "$LOGS/20-scan-word.txt" && echo PASS || echo FAIL)" "$LOGS/20-scan-word.txt"
    note scan_excel "$(grep -q 'RC=0' "$LOGS/21-scan-excel.txt" && echo PASS || echo FAIL)" "$LOGS/21-scan-excel.txt"
    note scan_powerpoint "$(grep -q 'RC=0' "$LOGS/22-scan-powerpoint.txt" && echo PASS || echo FAIL)" "$LOGS/22-scan-powerpoint.txt"

    python3 "$ROOT/tools/m2_diff.py" --m1-dir "$ROOT/logs/m1" --m2-dir "$LOGS" --tsv "$ROOT/reports/m2/M2-SYMBOL-DIFF.tsv" > "$LOGS/m1-m2-diff.txt" 2>&1
    note m1_m2_diff "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "$ROOT/reports/m2/M2-SYMBOL-DIFF.tsv"

    bash "$ROOT/tests/test_prune_runtime.sh" > "$LOGS/prune-runtime.txt" 2>&1
    note prune_runtime "$([ $? -eq 0 ] && echo PASS || echo FAIL)" "$LOGS/prune-runtime.txt"

    # Link with m2 before switching to slim, which omits development symlinks.
    compile_if_needed da-disks "$DARLING_SRC/tests/da-disks.c" -framework DiskArbitration -framework CoreFoundation -Wl,-sdk_version,10.15
    timeout -s KILL 15 darling shutdown </dev/null >/dev/null 2>&1 || true
    if [ ! -d "$SLIM_ROOT/libexec/darling" ]; then
        note slim_runtime_smoke FAIL "missing $SLIM_ROOT"
        return
    fi
    if [ ! -d "$SLIM_PREFIX" ]; then
        cp -a --reflink=always "$PREFIX" "$SLIM_PREFIX" && rm -f "$SLIM_PREFIX/.init.pid" "$SLIM_PREFIX/.darlingserver.sock" || {
            note slim_runtime_smoke FAIL "could not prepare $SLIM_PREFIX"
            return
        }
    fi
    run_slim_smoke
}

run_slim_smoke() {
    # Keep the environment local and report each failure in the parent shell.
    local PREFIX=$SLIM_PREFIX
    local -x DARLING_ROOT=$SLIM_ROOT/libexec/darling PATH=$SLIM_ROOT/bin:$PATH DPREFIX=$SLIM_PREFIX
    local disk_log="$LOGS/slim-root-disk.txt"
    if timeout -s KILL 25 darling shell "/Volumes/SystemRoot$BIN/da-disks" --name / </dev/null > "$disk_log" 2>&1 \
        && grep -Eq '^disk[0-9]+(s[0-9]+)*$' "$disk_log"; then
        note slim_root_disk PASS "$disk_log"
    else
        note slim_root_disk FAIL "$disk_log"
    fi

    local null_log="$LOGS/slim-dev-null.txt"
    if timeout -s KILL 25 darling shell /bin/sh -exc '
        test -c /dev/null
        printf test >/dev/null
        /bin/cat </dev/null >/dev/null
    ' </dev/null > "$null_log" 2>&1; then
        note slim_dev_null PASS "$null_log"
    else
        note slim_dev_null FAIL "$null_log"
    fi

    # Use fixed winter and summer instants to catch silent fallback to UTC.
    local zone_log="$LOGS/slim-zoneinfo.txt"
    if timeout -s KILL 25 darling shell /bin/sh -exc '
        export TZ=America/New_York
        test -s "/usr/share/zoneinfo/$TZ"
        test -s "/var/db/timezone/zoneinfo/$TZ"
        test "$(/bin/date -r 1704067200 +%z)" = -0500
        test "$(/bin/date -r 1719792000 +%z)" = -0400
    ' </dev/null > "$zone_log" 2>&1; then
        note slim_zoneinfo PASS "$zone_log"
    else
        note slim_zoneinfo FAIL "$zone_log"
    fi

    timeout -s KILL 25 darling shell /bin/sh -c "/Volumes/SystemRoot$BIN/constant_color_uaf_test && /Volumes/SystemRoot$BIN/gstate_copy_test && /Volumes/SystemRoot$BIN/cfcalendar_mt_test && /Volumes/SystemRoot$BIN/fontconfig_mt_test && /Volumes/SystemRoot$BIN/xim_text_input_test && /Volumes/SystemRoot$BIN/webkit_smoke_test && /Volumes/SystemRoot$BIN/madvise_dontneed_test && /Volumes/SystemRoot$BIN/wv_cache_heap_test && /Volumes/SystemRoot$BIN/nsaccessibility_orientation_test && /Volumes/SystemRoot$BIN/coretext_font_fallback_test && /Volumes/SystemRoot$BIN/appkit_launch_doc_open_test && /Volumes/SystemRoot$BIN/nsstackview_hugging_test && /Volumes/SystemRoot$BIN/nsfilemanager_replace_exdev_test && /Volumes/SystemRoot$BIN/coregraphics_m9_5_test" </dev/null > "$LOGS/slim-tests.txt" 2>&1
    local st_rc=$?
    local slog="$LOGS/slim-word-crash.log"
    local swlog="$LOGS/slim-word-windows.txt"
    rm -f "$slog" "$swlog" "$LOGS/slim-word.png"
    (darling shell env DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
        DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$BIN/libm3crash.dylib \
        M3_CRASH_OUT=/Volumes/SystemRoot$slog \
        "/Applications/Microsoft Word.app/Contents/MacOS/Microsoft Word" \
        "/Volumes/SystemRoot$SAMPLES/sample.docx" </dev/null > "$LOGS/slim-word-run.txt" 2>&1) &
    local spid=$!
    wait_for_window "$spid" 20 "$swlog" "sample |Word 2016 for Mac"
    local swrc=$?
    local swin=0; [ $swrc -eq 0 ] && swin=1
    [ $swin -eq 1 ] && { sleep 0.6; ffmpeg -hide_banner -loglevel error -f x11grab -video_size 1280x800 -i :98 -frames:v 1 -y "$LOGS/slim-word.png" >/dev/null 2>&1 || true; }
    stop_guest_app "Microsoft Word" "$spid" "$SAMPLES/sample.docx"
    local scrash=0
    [ -s "$slog" ] && grep -qE '^=== (CRASH_SIGNAL|UNCAUGHT_OBJECTIVE_C_EXCEPTION|CXX_TERMINATE) ===' "$slog" && scrash=1
    echo "$st_rc $swin $scrash" > "$LOGS/slim-status.txt"
    note slim_runtime_smoke \
        "$([ "$st_rc" -eq 0 ] && [ "$swin" -eq 1 ] && [ "$scrash" -eq 0 ] && echo PASS || echo FAIL)" \
        "tests_rc=$st_rc word_win=$swin word_crash=$scrash"

    # No document. Require a named PowerPoint window, not the menu bar.
    run_app_smoke slim_powerpoint "Microsoft PowerPoint" "" "title='(Microsoft PowerPoint|PowerPoint 2016 for Mac)'" 20
    timeout -s KILL 15 darling shutdown </dev/null >/dev/null 2>&1 || true
}

run_soak() {
    local tag=$1 app=$2 doc=$3 title_re=$4 max_s=$5
    local tsv="$LOGS/soak-$tag.tsv"
    printf 'run\twindow\tcrash\ttime_s\ttop_frame\tsignal\n' > "$tsv"
    local wins=0 crashes=0
    for i in $(seq 1 10); do
        local clog="$LOGS/soak-$tag-$i-crash.log"
        local rlog="$LOGS/soak-$tag-$i-run.txt"
        local wlog="$LOGS/soak-$tag-$i-windows.txt"
        rm -f "$clog" "$rlog" "$wlog"
        timeout -s KILL 15 darling shutdown >/dev/null 2>&1 || true
        local t_i=$EPOCHREALTIME
        if [ -n "$doc" ]; then
            (darling shell env DPREFIX="$PREFIX" DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
                DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$BIN/libm3crash.dylib \
                M3_CRASH_OUT=/Volumes/SystemRoot$clog \
                "/Applications/$app.app/Contents/MacOS/$app" \
                "/Volumes/SystemRoot$doc" </dev/null > "$rlog" 2>&1) &
        else
            (darling shell env DPREFIX="$PREFIX" DISPLAY=:98 DARLING_APPKIT_BACKEND=x11 \
                DYLD_INSERT_LIBRARIES=/Volumes/SystemRoot$BIN/libm3crash.dylib \
                M3_CRASH_OUT=/Volumes/SystemRoot$clog \
                "/Applications/$app.app/Contents/MacOS/$app" </dev/null > "$rlog" 2>&1) &
        fi
        local pid=$!
        wait_for_window "$pid" "$max_s" "$wlog" "$title_re"
        local wrc=$?
        local win=0
        [ $wrc -eq 0 ] && { win=1; sleep 1.0; }
        stop_guest_app "$app" "$pid" "$doc"
        local dt
        dt=$(awk -v s="$t_i" -v e="$EPOCHREALTIME" 'BEGIN { printf "%.1f", e - s }')
        local cr=0 sig=none top=none
        if [ -s "$clog" ] && grep -qE '^=== (CRASH_SIGNAL|UNCAUGHT_OBJECTIVE_C_EXCEPTION|CXX_TERMINATE) ===' "$clog"; then
            cr=1; crashes=$((crashes + 1))
            local sym
            sym=$(python3 "$ROOT/tools/m3_symbolize.py" "$clog" 2>/dev/null)
            sig=$(echo "$sym" | awk '/^signal=/{print $1; exit}')
            top=$(echo "$sym" | awk '/^#0 /{print $3, $4; exit}')
        fi
        [ $win -eq 1 ] && wins=$((wins + 1))
        printf '%d\t%d\t%d\t%s\t%s\t%s\n' "$i" "$win" "$cr" "$dt" "$top" "$sig" >> "$tsv"
        echo "  $tag[$i/10]: win=$win crash=$cr time=${dt}s sig=$sig top=$top"
    done
    note "soak_${tag}_10x" "$([ $wins -eq 10 ] && [ $crashes -eq 0 ] && echo PASS || echo FAIL)" \
        "wins=${wins}/10 crashes=${crashes}/10 tsv=$tsv"
}

ensure_xvfb

case "$MODE" in
    fast)
        run_warm_tests
        echo "== 3-app fast startup smoke (single warm prefix, early exit) =="
        run_app_smoke word "Microsoft Word" "$SAMPLES/sample.docx" "smoke-word|sample |Word 2016 for Mac" 20
        run_app_smoke excel "Microsoft Excel" "$SAMPLES/sample.xlsx" "smoke-excel|sample|Window|Excel 2016 for Mac|420x141" 20
        run_app_smoke powerpoint "Microsoft PowerPoint" "$SAMPLES/sample.pptx" "smoke-powerpoint|sample|PowerPoint|420x141|420x226" 20
        ;;
    full)
        run_warm_tests
        echo "== 3-app fast startup smoke =="
        run_app_smoke word "Microsoft Word" "$SAMPLES/sample.docx" "smoke-word|sample |Word 2016 for Mac" 20
        run_app_smoke excel "Microsoft Excel" "$SAMPLES/sample.xlsx" "smoke-excel|sample|Window|Excel 2016 for Mac|420x141" 20
        run_app_smoke powerpoint "Microsoft PowerPoint" "$SAMPLES/sample.pptx" "smoke-powerpoint|sample|PowerPoint|420x141|420x226" 20
        run_full_extras
        ;;
    soak)
        echo "== Soak mode: Word 10x open .docx & PowerPoint 10x launch =="
        run_soak word "Microsoft Word" "$SAMPLES/sample.docx" "sample |Word 2016 for Mac" 20
        run_soak ppt "Microsoft PowerPoint" "" "PowerPoint 2016 for Mac" 20
        ;;
esac

if command -v zstd >/dev/null 2>&1; then
    find "$LOGS" -type f -size +1M ! -name '*.zst' -print0 | xargs -0 -r zstd -q -f --rm
fi

TOTAL_T=$(elapsed)
echo "== summary ($MODE, total=$TOTAL_T) =="
cat "$SUMMARY"
echo "M5_${MODE^^}_RESULT $([ $FAILS -eq 0 ] && echo PASS || echo FAIL) failures=$FAILS wall=$TOTAL_T"
exit $([ $FAILS -eq 0 ] && echo 0 || echo 1)
