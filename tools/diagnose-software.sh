#!/bin/sh
# Optional PC-side companion: use an existing compatible software oot_replay.
# Keep independently replayed images distinct from the original --gfx-ref PNGs.
set -eu
umask 077
if [ "$#" -lt 3 ]; then
    echo "usage: $0 NEW_OUTPUT_DIR SOFTWARE_REPLAY CAPTURE..." >&2
    exit 2
fi
absolute() { case "$1" in /*) printf '%s\n' "$1" ;; *) printf '%s/%s\n' "$PWD" "$1" ;; esac; }
root=$(CDPATH= cd "$(dirname "$0")" && pwd)
out=$(absolute "$1"); sw=$(absolute "$2"); shift 2
[ -x "$sw" ] || exit 2
probe_file=${RGDS64_PROBE_FILE:-}
if [ -n "$probe_file" ]; then
    probe_file=$(absolute "$probe_file")
    [ -f "$probe_file" ] || exit 2
    awk -v cases="$#" '
        /^[[:space:]]*#/ || NF==0 {next}
        NF!=2 || $1 !~ /^case-[0-9][0-9][0-9][0-9]$/ || $2 !~ /^[0-9]+,[0-9]+$/ {bad=1;next}
        { split($2,p,","); i=substr($1,6)+0;
          if(i<1||i>cases||p[1]>=320||p[2]>=240||++count[$1]>8||
             ++seen[$1 SUBSEP (p[1]+0) SUBSEP (p[2]+0)]>1) bad=1 }
        END {exit bad}
    ' "$probe_file" || { echo 'Invalid probe manifest' >&2; exit 2; }
fi
# The collector refuses existing output paths. Validate before continuing.
[ ! -e "$out" ] || { echo 'Output already exists' >&2; exit 2; }
for cap do [ -f "$cap" ] || exit 2; done
failed=0
sh "$root/replay-corpus.sh" "$out" "$sw" - "$@" || failed=1
[ -d "$out" ] || exit 1
[ -n "$probe_file" ] || exit "$failed"
i=0
for input do
    i=$((i+1)); case_id=$(printf 'case-%04d' "$i")
    d="$out/$case_id"; cap=$(absolute "$input")
    [ -d "$d" ] || { failed=1; continue; }
    points=$(awk -v id="$case_id" '$1==id {split($2,p,","); printf "%d,%d\n",p[1],p[2]}' "$probe_file")
    printf 'point\texit\timage_vs_reference\n' > "$d/software-probes.tsv"
    for point in $points; do
        rc=0; match=unavailable
        if command -v timeout >/dev/null 2>&1; then
            GX_PROBE_ALL=1 timeout 60 "$sw" "$cap" --resolucao 320 --repeat 1 --probe "$point" \
                --out "$d/software-probe-$point.png" > "$d/software-probe-$point.log" 2>&1 || rc=$?
        else
            GX_PROBE_ALL=1 "$sw" "$cap" --resolucao 320 --repeat 1 --probe "$point" \
                --out "$d/software-probe-$point.png" > "$d/software-probe-$point.log" 2>&1 || rc=$?
        fi
        if [ "$rc" = 0 ] && { [ ! -s "$d/software-probe-$point.png" ] ||
            ! grep -Eq 'ruins=0([[:space:]]|$)' "$d/software-probe-$point.log" ||
            ! grep -q '\[sonda\]' "$d/software-probe-$point.log"; }; then rc=125; fi
        if [ "$rc" = 0 ] && [ -s "$d/software.png" ]; then
            if cmp -s "$d/software.png" "$d/software-probe-$point.png"; then match=identical; else match=changed; fi
        fi
        printf '%s\t%s\t%s\n' "$point" "$rc" "$match" >> "$d/software-probes.tsv"
        if [ "$rc" != 0 ] || [ "$match" != identical ]; then failed=1; fi
    done
done
exit "$failed"
