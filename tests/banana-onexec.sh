#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sleep_bin=$(command -v sleep)
sleep_bin=$(readlink -f "$sleep_bin")
(
    exec sh -c 'sh "$1/tools/banana-benchmark-onexec.sh" "$$" "$2" "$3" & exec "$2" 3' x "$repo" "$sleep_bin" "$tmp"
) &
p=$!
wait "$p"
log=$(find "$tmp" -name 'benchmark-startup.*' -type f -print)
test -n "$log"
grep -q '^# startup capture' "$log"
grep -q "session schema=1 pid=$p " "$log"
# A short-lived game must be rejected as an incomplete 65-second capture.
if python3 "$repo/tools/banana-external-report.py" "$log" >/dev/null 2>&1; then
    echo 'unexpected accepted incomplete report' >&2
    exit 1
fi
