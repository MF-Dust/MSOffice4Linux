#!/usr/bin/env bash
# D9.4c 非执行预检黑盒验收（自建样本，零来宾执行，无 x 映射宿主检查）。
# 用法: bash tests/compat/preflight/run.sh [runner 路径，默认 $root/build/compat/macho-run]
# 可选环境变量:
#   COMPAT_PREFLIGHT_OBJ_DIR  私有快照 .o 目录（默认取 runner 所在目录）
#   COMPAT_SRC_DIR            loader.h/preflight.h 所在源码目录（默认从 .d 文件推断或 $root/compat）
#   PREFLIGHT_SAVE_DIR        若设置，保存各命名用例预检 JSON 到该目录供证据汇总引用
set -euo pipefail

fx=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$fx/../../.." && pwd -P)
runner_arg=${1:-"$root/build/compat/macho-run"}
if [[ $# -gt 1 ]]; then
    echo "usage: $0 [macho-run]" >&2
    exit 2
fi
if [[ ! -f $runner_arg || ! -x $runner_arg ]]; then
    echo "runner 不存在或不可执行: $runner_arg" >&2
    exit 2
fi
runner=$(realpath -- "$runner_arg")
script_dir="$fx"
fixtures="$fx/fixtures"
verify_py="$script_dir/verify_case.py"

# 所有来宾/宿主检查统一: 关闭 core dump、独立 HOME/TMPDIR、独立临时工作目录。
ulimit -c 0
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
export HOME="$work/home" TMPDIR="$work/tmp"
mkdir -p "$HOME" "$TMPDIR"

# 规格要求的编译命令与参数（仅把相对 include/lib 根展开为绝对路径以便跨 cwd 调用）。
cc=(clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -ffreestanding
    -I"$root/tests/compat/include" -L"$root/tests/compat")
mkdylib() { # src out install_name [extra...]
    local src=$1 out=$2 id=$3
    shift 3
    "${cc[@]}" -dynamiclib -Wl,-install_name,"$id" "$@" "$src" -lSystem -o "$out"
}
mkexe() { # src out [extra...]
    local src=$1 out=$2
    shift 2
    "${cc[@]}" "$@" "$src" -lSystem -o "$out"
}

# ---- 构建自建样本（构建期失败直接报错退出 1，不伪造运行结果）----
for d in chain cycle weak term miss badinit badterm tls badpath misslib noexec helpers det-cwd json-cwd; do
    mkdir -p "$work/$d"
done

# 1. 合法链 主程序+A+B（A 依赖 B，main 链 A、B）
mkdylib "$fixtures/chain_b.c" "$work/chain/libB.dylib" '@loader_path/libB.dylib'
mkdylib "$fixtures/chain_a.c" "$work/chain/libA.dylib" '@loader_path/libA.dylib' "$work/chain/libB.dylib"
mkexe "$fixtures/chain_main.c" "$work/chain/guest" "$work/chain/libA.dylib" "$work/chain/libB.dylib"

# 2. 环 A <-> B（-needed_library 强制 LC_LOAD_DYLIB 回边）
mkdylib "$fixtures/cyc_a.c" "$work/helpers/libCycA-first.dylib" '@loader_path/libCycA.dylib'
mkdylib "$fixtures/cyc_b.c" "$work/cycle/libCycB.dylib" '@loader_path/libCycB.dylib' "$work/helpers/libCycA-first.dylib"
mkdylib "$fixtures/cyc_a.c" "$work/cycle/libCycA.dylib" '@loader_path/libCycA.dylib' -Xlinker -needed_library -Xlinker "$work/cycle/libCycB.dylib"
mkexe "$fixtures/cyc_main.c" "$work/cycle/guest" "$work/cycle/libCycA.dylib" "$work/cycle/libCycB.dylib"

# 3. 弱库缺失（LC_LOAD_WEAK_DYLIB 指向可执行目录旁不存在的 dylib，含 weak_import 符号）
mkdir -p "$work/weak-link-only"
mkdylib "$fixtures/weak_opt.c" "$work/weak-link-only/libOpt.dylib" '@executable_path/libOpt.dylib'
mkexe "$fixtures/weak_missing_main.c" "$work/weak/guest" -Xlinker -weak_library -Xlinker "$work/weak-link-only/libOpt.dylib"
rm -f "$work/weak-link-only/libOpt.dylib"

# 4. 含合法终止器（__mod_term_func 节类型 S_MOD_TERM_FUNC_POINTERS）正例
mkexe "$fixtures/term_valid.c" "$work/term/guest"

# 5. 缺失强导入：先用完整 libDep 链接，再放入同安装名但少一个导出的 libDep
mkdylib "$fixtures/missing_dep.c" "$work/helpers/libDep-full.dylib" '@loader_path/libDep.dylib'
mkexe "$fixtures/missing_strong_main.c" "$work/miss/guest" "$work/helpers/libDep-full.dylib"
mkdylib "$fixtures/missing_dep.c" "$work/miss/libDep.dylib" '@loader_path/libDep.dylib' -DPF_REDUCED

# 6/7. 非法初始化表 / 非法终止表
mkexe "$fixtures/bad_init_table.c" "$work/badinit/guest"
mkexe "$fixtures/bad_term_table.c" "$work/badterm/guest"

# 8. 非法 rpath 路径 与 缺强库
mkexe "$fixtures/term_valid.c" "$work/badpath/guest" -Wl,-rpath,@executable_path/../../outside
mkdylib "$fixtures/weak_opt.c" "$work/helpers/libGone.dylib" '@loader_path/libGone.dylib'
mkexe "$fixtures/simple_main.c" "$work/misslib/guest" "$work/helpers/libGone.dylib"

# TLS 正例（待真实 tls.cpp 合入后复验）
mkdylib "$fixtures/tls_lib.c" "$work/tls/libTls.dylib" '@loader_path/libTls.dylib'
mkexe "$fixtures/tls_main.c" "$work/tls/guest" "$work/tls/libTls.dylib"

# noexec_check 样本
mkexe "$fixtures/noexec_fixture.c" "$work/noexec/guest"

# ---- 运行辅助 ----
last_rc=0
invoke_preflight() { # cwd runner-cmd json-mode-exe [json-file]
    local cwd=$1 rpath=$2 out=$3 err=$4 exe=$5 json_file=${6:-}
    last_rc=0
    if [[ -n $json_file ]]; then
        ( cd "$cwd" && ulimit -c 0 && exec timeout 10 "$rpath" --preflight --json "$json_file" "$exe" ) \
            </dev/null >"$out" 2>"$err" || last_rc=$?
    else
        ( cd "$cwd" && ulimit -c 0 && exec timeout 10 "$rpath" --preflight "$exe" ) \
            </dev/null >"$out" 2>"$err" || last_rc=$?
    fi
}

passed=0
failed=0

report_result() { # name ok_bool detail
    local name=$1 ok=$2 detail=${3:-}
    if [[ $ok == 1 ]]; then
        echo "PASS preflight_$name"
        passed=$((passed + 1))
    else
        echo "FAIL preflight_$name: $detail" >&2
        failed=$((failed + 1))
    fi
}

run_case() { # name expected-not-used dir
    local name=$1 dir=$2
    local out="$work/$name.stdout.json" err="$work/$name.stderr.txt"
    invoke_preflight "$work/json-cwd" "$runner" "$out" "$err" "$dir/guest"
    local rc=$last_rc
    local log="$work/$name.verify.log"
    if [[ -n ${PREFLIGHT_SAVE_DIR:-} && -s $out ]]; then
        mkdir -p "$PREFLIGHT_SAVE_DIR"
        cp -- "$out" "$PREFLIGHT_SAVE_DIR/$name.json"
    fi
    if python3 -B "$verify_py" --root "$root" --name "$name" \
        --json "$out" --stdout "$out" --stderr "$err" --rc "$rc" >"$log" 2>&1; then
        report_result "$name" 1
    else
        report_result "$name" 0 "$(tr '\n' ' ' < "$log" | head -c 600)"
    fi
}

# ---- 规格逐项用例 ----
run_case chain_ok "$work/chain"
run_case cycle_ok "$work/cycle"
run_case weak_missing_ok "$work/weak"
run_case terminator_ok "$work/term"
run_case missing_strong_import "$work/miss"
run_case invalid_init_table "$work/badinit"
run_case invalid_term_table "$work/badterm"
run_case missing_library "$work/misslib"
run_case invalid_rpath "$work/badpath"
run_case noexec_fixture_preflight "$work/noexec"

# 确定性：cwd（临时目录 vs 仓库根）× runner 路径（相对 vs 绝对）四份 JSON 逐字节相同 + compare 等价
det_dir="$work/determinism"
mkdir -p "$det_dir"
runner_abs="$runner"
runner_rel_from_tmp=$(python3 -B -c 'import os,sys; print(os.path.relpath(sys.argv[1], sys.argv[2]))' "$runner_abs" "$work/det-cwd")
runner_rel_from_root=$(python3 -B -c 'import os,sys; print(os.path.relpath(sys.argv[1], sys.argv[2]))' "$runner_abs" "$root")

det_rcs=()
invoke_preflight "$work/det-cwd" "$runner_rel_from_tmp" "$det_dir/r1.json" "$det_dir/r1.err" "$work/chain/guest"; det_rcs+=("$last_rc")
invoke_preflight "$work/det-cwd" "$runner_abs"               "$det_dir/r2.json" "$det_dir/r2.err" "$work/chain/guest"; det_rcs+=("$last_rc")
invoke_preflight "$root"        "$runner_rel_from_root"     "$det_dir/r3.json" "$det_dir/r3.err" "$work/chain/guest"; det_rcs+=("$last_rc")
invoke_preflight "$root"        "$runner_abs"               "$det_dir/r4.json" "$det_dir/r4.err" "$work/chain/guest"; det_rcs+=("$last_rc")

det_ok=1
for rc in "${det_rcs[@]}"; do
    [[ $rc -eq 0 ]] || det_ok=0
done
for i in 2 3 4; do
    cmp -s "$det_dir/r1.json" "$det_dir/r$i.json" || det_ok=0
done
if ! python3 -B "$verify_py" --mode determinism --root "$root" \
    --files "$det_dir/r1.json" "$det_dir/r2.json" "$det_dir/r3.json" "$det_dir/r4.json" >"$det_dir/det.log" 2>&1; then
    det_ok=0
fi
report_result determinism "$det_ok" "rcs=${det_rcs[*]} $(tr '\n' ' ' < "$det_dir/det.log" | head -c 400)"

# --json FILE 模式：stdout 为空，文件内容与 stdout 模式一致（正例 + 反例）。
run_json_file_case() { # out_case_name inner_case_name dir ref_json exp_rc
    local name=$1 inner=$2 src_dir=$3 ref_json=$4 exp_rc=$5
    local out="$work/$name.json" stdout="$work/$name.stdout" stderr="$work/$name.stderr"
    invoke_preflight "$work/json-cwd" "$runner" "$stdout" "$stderr" "$src_dir/guest" "$out"
    local rc=$last_rc ok=1
    [[ $rc -eq $exp_rc && ! -s $stdout ]] || ok=0
    cmp -s "$out" "$ref_json" || ok=0
    if ! python3 -B "$verify_py" --mode json-file --root "$root" --name "$inner" \
        --json "$out" --stdout "$stdout" --stderr "$stderr" --rc "$rc" --ref-json "$ref_json" \
        >"$work/$name.verify.log" 2>&1; then
        ok=0
    fi
    if [[ $ok -eq 1 ]]; then
        report_result "$name" 1
    else
        report_result "$name" 0 "rc=$rc expected=$exp_rc $(tr '\n' ' ' < "$work/$name.verify.log" | head -c 300)"
    fi
}
run_json_file_case json_file_ok chain_ok "$work/chain" "$work/chain_ok.stdout.json" 0
run_json_file_case json_file_reject missing_strong_import "$work/miss" "$work/missing_strong_import.stdout.json" 126

# noexec_check：链接私有快照除 macho_run.o 外全部 .o + host 库（-fexceptions），宿主断言零 x 段权限与零副作用
obj_dir=${COMPAT_PREFLIGHT_OBJ_DIR:-$(dirname -- "$runner")}
src_dir=${COMPAT_SRC_DIR:-}
if [[ -z $src_dir || ! -f $src_dir/loader.h ]]; then
    src_dir=""
    # prepare-agent.sh 布局：logs/agent-X/compat-src 与 logs/agent-X/build-* 同级
    sibling_src=$(cd -- "$obj_dir/.." 2>/dev/null && pwd -P)/compat-src
    if [[ -f $sibling_src/loader.h ]]; then
        src_dir=$sibling_src
    elif [[ -f $obj_dir/loader.d ]]; then
        candidate=$(python3 -B - "$obj_dir/loader.d" <<'EOF'
import sys
from pathlib import Path
tokens = Path(sys.argv[1]).read_text().replace(':', ' ').split()
for t in tokens:
    if t.endswith('loader.cpp') and Path(t).is_absolute():
        print(str(Path(t).resolve().parent))
        break
EOF
        )
        if [[ -n $candidate && -f $candidate/loader.h ]]; then
            src_dir=$candidate
        fi
    fi
fi
if [[ -z $src_dir || ! -f $src_dir/loader.h ]]; then
    src_dir="$root/compat"
fi
src_dir=$(realpath -- "$src_dir")

mapfile -t objs < <(find "$obj_dir" -name '*.o' ! -name 'macho_run.o' | sort)

if [[ ! -f $obj_dir/loader.o || ! -f $obj_dir/preflight.o ]]; then
    echo "缺少 loader.o/preflight.o（obj_dir=$obj_dir），无法链接 noexec_check" >&2
    noexec_build_ok=0
else
    noexec_build_ok=1
fi

noexec_ok=0
if [[ $noexec_build_ok -eq 1 ]]; then
    llvm_cxx=$(llvm-config --cxxflags)
    llvm_libs=$(llvm-config --ldflags --libs object --system-libs)
    host_pkg_libs=$(pkg-config --libs cairo-pdf libpng icu-i18n icu-uc libxml-2.0 fontconfig freetype2 harfbuzz cairo-ft)
    # shellcheck disable=SC2086
    if timeout 120 clang++ $llvm_cxx -fexceptions -I"$src_dir" \
        -o "$work/noexec_check" "$script_dir/noexec_check.cpp" "${objs[@]}" \
        $llvm_libs $host_pkg_libs -lz -lsqlite3 -ljpeg -lcrypto -lresolv -lm -pthread >"$work/noexec_build.log" 2>&1; then
        noexec_run_out="$work/noexec_check.out"
        noexec_rc=0
        ( cd "$work/json-cwd" && ulimit -c 0 && exec timeout 10 "$work/noexec_check" "$work/noexec/guest" ) \
            </dev/null >"$noexec_run_out" 2>&1 || noexec_rc=$?
        if [[ $noexec_rc -eq 0 ]] && grep -Fq 'PASS preflight_no_exec_mappings' "$noexec_run_out"; then
            noexec_ok=1
        fi
    else
        echo "noexec_check 编译失败:" >&2
        tail -20 "$work/noexec_build.log" >&2
    fi
fi
report_result no_exec_mappings "$noexec_ok" "详见上方编译/运行日志（若含 EXECUTABLE GUEST MAPPING BUG 需立即上报）"

# 含有效 TLS 模板的正例：预期完整预检 ok=true
run_case tls_valid "$work/tls"

echo "preflight summary: passed=$passed failed=$failed total=$((passed + failed))"
if [[ $failed -ne 0 ]]; then
    exit 1
fi
exit 0
