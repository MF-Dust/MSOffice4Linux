#!/usr/bin/env bash
# D13 common-library black-box guest tests (zlib, SQLite, libxml2).
# Usage: bash tests/compat/commonlib/run.sh [/absolute/path/to/macho-run]
set -uo pipefail

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)
sdk="$root/tests/compat"

if [[ $# -gt 1 ]]; then
    echo "usage: $0 [/absolute/path/to/macho-run]" >&2
    exit 2
fi
runner=${1:-"$root/build/compat/macho-run"}
if [[ ! -x "$runner" || ! -f "$runner" ]]; then
    echo "commonlib runner is not executable: $runner" >&2
    exit 2
fi
runner=$(realpath "$runner")

work=$(mktemp -d)
work=$(realpath "$work")
listener_pid=""

cleanup() {
    if [[ -n "$listener_pid" ]]; then
        kill "$listener_pid" 2>/dev/null || true
        wait "$listener_pid" 2>/dev/null || true
    fi
    rm -rf -- "$work"
}
trap cleanup EXIT INT TERM

echo "commonlib: runner=$runner"
echo "commonlib: work=$work"

# 1. Host ABI check (sizes, offsets, constants, zlib version-string acceptance).
cc_host=${HOST_CC:-cc}
abi_bin="$work/abi_check"
abi_cflags=$(pkg-config --cflags libxml-2.0)
abi_libs="$(pkg-config --libs libxml-2.0) -lz -lsqlite3"
# shellcheck disable=SC2086
if ! $cc_host -O2 -Wall -Wextra -Wno-deprecated-declarations $abi_cflags \
        "$fx/abi_check.c" -o "$abi_bin" $abi_libs >"$work/abi_build.log" 2>&1; then
    cat "$work/abi_build.log" >&2
    echo "commonlib abi_check build failed" >&2
    exit 1
fi
( ulimit -c 0; timeout 10 "$abi_bin" </dev/null >"$work/abi_probe.txt" 2>"$work/abi_probe.err" )
if [[ $? -ne 0 ]]; then
    echo "commonlib abi_check execution failed" >&2
    cat "$work/abi_probe.err" >&2
    exit 1
fi

# 2. Compile freestanding Mach-O guests against our own minimal headers + .tbd files.
cc_guest=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding -fno-builtin
          -fstack-protector-strong -O2 -Wall -Wextra -Wno-unused-function
          -I"$fx/include" -L"$sdk"
          "$fx/libz.tbd" "$fx/libsqlite3.tbd" "$fx/libxml2.tbd" -lSystem)

for name in guest_zlib guest_sqlite guest_xml; do
    if ! "${cc_guest[@]}" "$fx/$name.c" -o "$work/$name" >"$work/${name}_build.log" 2>&1; then
        echo "commonlib guest build failed: $name" >&2
        cat "$work/${name}_build.log" >&2
        exit 1
    fi
    if [[ -s "$work/${name}_build.log" ]]; then
        echo "commonlib guest compiler emitted diagnostics for $name:" >&2
        cat "$work/${name}_build.log" >&2
    fi
done

# Verify private runner exports and .tbd / bindings.txt consistency and guest imports.
( ulimit -c 0; timeout 10 "$runner" --exports </dev/null >"$work/runner_exports.txt" 2>"$work/runner_exports.err" )
if [[ $? -ne 0 ]]; then
    echo "commonlib runner --exports failed" >&2
    cat "$work/runner_exports.err" >&2
    exit 1
fi
if ! python3 -B "$fx/check_sdk_abi.py" "$root" "$work/abi_probe.txt" "$work/runner_exports.txt" \
        "$work/guest_zlib" "$work/guest_sqlite" "$work/guest_xml" >"$work/sdk_check.txt" 2>&1; then
    cat "$work/sdk_check.txt" >&2
    echo "commonlib SDK ABI / tbd parity check failed" >&2
    exit 1
fi
cat "$work/sdk_check.txt"

# 3. Local loopback TCP listener (127.0.0.1 ephemeral port) counting every accepted connection.
port_file="$work/port.txt"
count_file="$work/tcp_count.txt"
printf '0' >"$count_file"
python3 - "$port_file" "$count_file" <<'PY' &
import socket, sys, time
port_path, count_path = sys.argv[1], sys.argv[2]
srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", 0))
srv.listen(8)
srv.settimeout(0.2)
with open(port_path, "w") as f:
    f.write(str(srv.getsockname()[1]))
    f.flush()
n = 0
deadline = time.monotonic() + 120.0
while time.monotonic() < deadline:
    try:
        conn, _ = srv.accept()
    except socket.timeout:
        continue
    except OSError:
        break
    n += 1
    with open(count_path, "w") as f:
        f.write(str(n))
    try:
        conn.sendall(b"HTTP/1.0 200 OK\r\nContent-Length: 3\r\n\r\nxxx")
    except OSError:
        pass
    conn.close()
srv.close()
PY
listener_pid=$!

for _ in $(seq 1 100); do
    if [[ -s "$port_file" ]]; then break; fi
    sleep 0.02
done
if [[ ! -s "$port_file" ]]; then
    echo "commonlib local listener failed to start" >&2
    exit 1
fi
port=$(cat "$port_file")
http_base="http://127.0.0.1:$port"
echo "commonlib local loopback listener on $http_base"

passed=0
failed=0
fail_details=()

# run_case <name> <binary> <subcase> [expected-detail-substring] [extra args...]
run_case() {
    local name=$1 bin=$2 sub=$3 expect=$4
    shift 4
    local gdir
    gdir=$(mktemp -d "$work/guest-XXXXXX")
    mkdir -p "$gdir/home" "$gdir/tmp" "$gdir/数据 子目录"

    if [[ "$sub" == "local_file" ]]; then
        printf '%s' '<local xmlns="urn:loc"><msg>本地文件正文</msg></local>' >"$gdir/本地 文档.xml"
    fi

    local canary=""
    if [[ "$sub" == "xxe_deny" ]]; then
        canary=$(python3 -c 'import secrets; print("CANARY_" + secrets.token_hex(24))')
        printf '%s\n' "$canary" >"$gdir/secret_canary.txt"
        set -- "$gdir" "$sub" "$http_base" "$canary" "file://$gdir/secret_canary.txt"
    else
        set -- "$gdir" "$sub"
    fi

    local rc=0
    ( cd "$gdir/tmp" && ulimit -c 0 && HOME="$gdir/home" TMPDIR="$gdir/tmp" \
        timeout 10 "$runner" "$work/$bin" "$@" </dev/null ) >"$gdir/stdout" 2>"$gdir/stderr" || rc=$?

    local ok=1
    if [[ $rc -ne 0 ]]; then ok=0; fi
    if [[ -n "$expect" ]] && ! grep -Fq "$expect" "$gdir/stdout"; then ok=0; fi
    # Canary must never leak into guest stdout or stderr either.
    if [[ -n "$canary" ]]; then
        if grep -Fq "$canary" "$gdir/stdout" "$gdir/stderr"; then ok=0; fi
    fi

    if [[ $ok -eq 1 ]]; then
        echo "PASS commonlib_$name"
        passed=$((passed + 1))
    else
        echo "FAIL commonlib_$name (rc=$rc, expected='$expect')" >&2
        sed -n '1,20p' "$gdir/stdout" >&2 || true
        sed -n '1,20p' "$gdir/stderr" >&2 || true
        failed=$((failed + 1))
        fail_details+=("$name")
    fi
}

run_case "zlib_roundtrip"      guest_zlib "roundtrip"   "ZLIB_ROUNDTRIP_DETAIL"
run_case "zlib_corrupt"        guest_zlib "corrupt"     "ZLIB_CORRUPT_DETAIL"
run_case "zlib_stream_gz"      guest_zlib "stream_gz"   "ZLIB_STREAM_GZ_DETAIL"
run_case "zlib_versions"       guest_zlib "versions"    "ZLIB_VERSIONS_DETAIL"

run_case "sqlite_memory_tx"    guest_sqlite "memory_tx" "SQLITE_MEMORY_TX_DETAIL"
run_case "sqlite_file_reopen"  guest_sqlite "file_reopen" "SQLITE_FILE_REOPEN_DETAIL"
run_case "sqlite_utf16_misc"   guest_sqlite "utf16_misc" "SQLITE_UTF16_MISC_DETAIL"
run_case "sqlite_config_trace_vtab" guest_sqlite "config_trace_vtab" "SQLITE_CONFIG_TRACE_VTAB_DETAIL"

run_case "xml_ns_text"         guest_xml "ns_text"      "XML_NS_TEXT_DETAIL"
run_case "xml_bad_syntax"      guest_xml "bad_syntax"   "XML_BAD_SYNTAX_DETAIL"
run_case "xml_xxe_deny"        guest_xml "xxe_deny"     "XML_XXE_DENY_DETAIL"
run_case "xml_local_file"      guest_xml "local_file"   "XML_LOCAL_FILE_DETAIL"
run_case "xml_reader_xpath_regexp" guest_xml "reader_xpath_regexp" "XML_READER_XPATH_REGEXP_DETAIL"
run_case "xml_push_sax"        guest_xml "push_sax"     "XML_PUSH_SAX_DETAIL"
run_case "xml_error_cb"        guest_xml "error_cb"     "XML_ERROR_CB_DETAIL"

# Stop listener and verify zero TCP connections were attempted by libxml2.
kill "$listener_pid" 2>/dev/null || true
wait "$listener_pid" 2>/dev/null || true
listener_pid=""
tcp_conns=$(cat "$count_file" 2>/dev/null || printf '0')
if [[ "$tcp_conns" == "0" ]]; then
    echo "PASS commonlib_xml_zero_network_connections"
    passed=$((passed + 1))
else
    echo "FAIL commonlib_xml_zero_network_connections: accepted TCP connections=$tcp_conns" >&2
    failed=$((failed + 1))
    fail_details+=("xml_zero_network_connections")
fi

echo "commonlib fixtures: $passed passed, $failed failed"
if [[ $failed -gt 0 ]]; then
    echo "failed cases: ${fail_details[*]}" >&2
    exit 1
fi
exit 0
