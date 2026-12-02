# Shared BananaOS Ports opt-in for apps that own both panels.
# Adapted from zelda3-rgds's launcher. No backlight probing or brightness
# changes: relinquish the one-panel mode only if run-port supplied a marker.
rgds_restore_companion_panel() {
    (
        marker=$1
        root=$2
        [ -e "$marker" ] || exit 0
        IFS= read -r device < "$marker" || exit 1
        case "$device" in "$root"/*) ;; *) exit 1 ;; esac
        name=${device#"$root"/}
        case "$name" in ''|.*|*[!a-zA-Z0-9._-]*|*..*) exit 1 ;; esac
        control="$root/$name/bl_power"
        [ -e "$control" ] && [ -w "$control" ] || exit 1
        printf '0\n' 2>/dev/null > "$control" || exit 1
        IFS= read -r power < "$control" && [ "$power" = 0 ] || exit 1
        # The marker makes bananad turn the companion panel off again on wake.
        # Remove only the marker we adopted and only after power was restored.
        IFS= read -r current < "$marker" && [ "$current" = "$device" ] || exit 1
        rm -f -- "$marker"
    )
}
