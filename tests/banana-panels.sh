#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
. "$repo/ports/miyoo64/common/rgds-panels.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
root="$tmp/backlight"
marker="$tmp/panel-off"
mkdir -p "$root/panel.1" "$tmp/other"
printf '4\n' > "$root/panel.1/bl_power"
printf '4\n' > "$tmp/other/bl_power"
rgds_restore_companion_panel "$marker" "$root"
[ "$(cat "$root/panel.1/bl_power")" = 4 ]
printf '%s\n' "$root/../other" > "$marker"
if rgds_restore_companion_panel "$marker" "$root"; then exit 1; fi
[ -e "$marker" ] && [ "$(cat "$tmp/other/bl_power")" = 4 ]
printf '%s\n' "$root/missing" > "$marker"
if rgds_restore_companion_panel "$marker" "$root"; then exit 1; fi
[ -e "$marker" ]
printf '%s\n' "$root/panel.1" > "$marker"
rgds_restore_companion_panel "$marker" "$root"
[ ! -e "$marker" ] && [ "$(cat "$root/panel.1/bl_power")" = 0 ]
printf '%s\n' 'BananaOS companion panel opt-in and failure safety passed (fixture).'
