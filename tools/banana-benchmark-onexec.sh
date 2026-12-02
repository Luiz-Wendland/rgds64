#!/bin/sh
# Opt-in launcher helper. The caller execs the game with the same PID.
# This observer never changes governors, clocks, Panfrost or panel settings.
set -eu
[ "$#" -eq 3 ] || { echo 'usage: banana-benchmark-onexec.sh PID EXECUTABLE LOG_DIR' >&2; exit 2; }
pid=$1 expected=$2 out=$3
case "$pid" in ''|0|*[!0-9]*) exit 2;; esac
case "$expected" in /*) ;; *) exit 2;; esac
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
expected=$(readlink -f "$expected")
[ -r "$here/banana-sample.sh" ] && [ -d "$out" ] || exit 2
# Verify the PID was not recycled while waiting for exec.
start_of() {
    IFS= read -r s < "/proc/$pid/stat" || return 1
    s=${s##*) }
    set -- $s
    [ "$#" -ge 20 ] || return 1
    printf '%s\n' "${20}"
}
identity=$(start_of) || exit 1
for delay in 0 1 2 3 4 5 6 7 8 9 10; do
    [ "$(start_of)" = "$identity" ] || exit 1
    actual=$(readlink "/proc/$pid/exe" 2>/dev/null || :)
    if [ "$actual" = "$expected" ]; then
        log=$(mktemp "$out/benchmark-startup.XXXXXX") || exit 1
        { printf '# startup capture; mixed scenes, not an A/B gameplay window\n'
          sh "$here/banana-sample.sh" "$pid" 65
        } >"$log"
        exit $?
    fi
    case "$delay" in 10) break;; esac
    sleep 1
done
echo 'banana benchmark: game exec not observed' >&2
exit 1
