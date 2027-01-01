#!/usr/bin/env bash
# D9.5 reuse experiments — single reproducible entry point.
# Usage: tests/compat/reuse/run_all.sh [out_dir]
# Writes all build artifacts and JSON/log outputs only into <out_dir> (or a fresh
# directory under logs/agent-D/ when omitted). Never writes into tests/compat/reuse/.
set -uo pipefail
ulimit -c 0

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd -P)
OUT_ARG=${1:-}
if [[ -n "$OUT_ARG" ]]; then
    mkdir -p "$OUT_ARG"
    OUT=$(cd "$OUT_ARG" && pwd -P)
else
    mkdir -p "$REPO/logs/agent-D"
    OUT=$(mktemp -d "$REPO/logs/agent-D/d95-run-XXXXXXXX")
fi

export PYTHONDONTWRITEBYTECODE=1
export HOME="$OUT/_runner_home"
export TMPDIR="$OUT/_runner_tmp"
mkdir -p "$HOME" "$TMPDIR"

: > "$OUT/.rcs"
for pair in "libs run_libs.py" "objc run_objc.py" "cxx run_cxx.py"; do
    name=${pair%% *}
    script=${pair#* }
    python3 -B "$REPO/tests/compat/reuse/$script" --out "$OUT/$name" > "$OUT/run_${name}.log" 2>&1
    rc=$?
    echo "$name $rc" >> "$OUT/.rcs"
    echo "step $name exit=$rc"
done

python3 - "$OUT" <<'EOF'
import json, sys
from pathlib import Path
out = Path(sys.argv[1])
rcs = {}
for line in (out / ".rcs").read_text().splitlines():
    k, v = line.split()
    rcs[k] = int(v)
summary = {
    "overall_pass": all(v == 0 for v in rcs.values()),
    "step_exit_codes": rcs,
    "json_reports": {
        "libs": str(out / "libs" / "libs-report.json"),
        "objc": str(out / "objc" / "objc-report.json"),
        "cxx": str(out / "cxx" / "cxx-report.json"),
    },
}
(out / "run_all-summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
print(json.dumps(summary))
EOF

python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["overall_pass"] else 1)' "$OUT/run_all-summary.json"
exit $?
