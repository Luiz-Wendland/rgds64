#!/bin/sh
# BusyBox-compatible exporter. Invoke manually after an abnormal exit too:
# sh rgds-perf-export.sh run.log state
set -eu
umask 077
scriptdir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
log=${1:?run.log required}
state=${2:?state directory required}
[ -f "$log" ] && [ -d "$state" ] || exit 2
out=$(mktemp -d "$state/performance.XXXXXX")
trap 'rm -rf "$out"' EXIT HUP INT TERM
awk -v output="$out" -f "$scriptdir/rgds-perf-export.awk" "$log"
# The pointer is replaced only after all files were produced successfully.
name=${out##*/}
pointer=$(mktemp "$state/.performance.latest.XXXXXX")
printf '%s\n' "$name" > "$pointer"
mv -f "$pointer" "$state/performance.latest"
trap - EXIT HUP INT TERM
printf '[rgds-perf] report=%s\n' "$out"
