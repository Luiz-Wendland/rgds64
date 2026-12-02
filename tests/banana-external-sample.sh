#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Use an actual process and its /proc values. Host clock/thermal devices
# are allowed to be absent. No fake clocks or privileged operations.
sh "$repo/tools/banana-sample.sh" "$$" 1 > "$tmp/sample"
grep -q 'sample=0 ' "$tmp/sample"
grep -q 'sample=1 ' "$tmp/sample"
grep -q '^\[rgds-external\] complete$' "$tmp/sample"
python3 "$repo/tools/banana-external-report.py" "$tmp/sample" > "$tmp/report"
python3 - "$tmp/report" <<'PY'
import json,sys
r=json.load(open(sys.argv[1]))["captures"][0]
assert r["seconds"]>=1 and r["cpu_pct_one_core"]>=0
assert r["session"]["clk_tck"].isdigit()
PY
if sh "$repo/tools/banana-sample.sh" invalid 1; then exit 1; fi
