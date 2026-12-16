#!/usr/bin/env bash
set -euo pipefail

# The same script also ships without the repository (live media/app bundles).
# Use the shared UI only when its complete runtime is available.
TMOS_UI_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ -f "$TMOS_UI_ROOT/build/with-cli-box.sh" && -f "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh" ]]; then
    source "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh"
    tma_ui_bootstrap 'TMOS WIFI MODULE CLEANUP' "$TMOS_UI_ROOT" "$TMOS_LOG_ROOT/TMOS/helpers/prune-wireless-modules.log" "$0" "$@"
    tma_ui_begin 'TMOS WIFI MODULE CLEANUP'
    tma_plan_singleton "action-${BASHPID}-prune-wireless-modules" 'TMOS WIFI MODULE CLEANUP'
fi

kernel_root=${1:?kernel module tree root required}
[[ -d $kernel_root ]] || {
    printf 'prune-wireless-modules: kernel module tree is missing: %s\n' "$kernel_root" >&2
    exit 1
}

# Remove Linux WLAN drivers and their shared 802.11 stacks. Keep wired NIC
# drivers such as r8169, which this machine uses for its Realtek RTL8125B LAN.
printf 'prune-wireless-modules: inspecting kernel module tree %s.\n' "$kernel_root"
removed_count=0
removed_bytes=0
for relative in \
    drivers/net/wireless \
    drivers/staging/rtl8723bs \
    net/wireless \
    net/mac80211; do
    path="$kernel_root/$relative"
    if [[ -e $path ]]; then
        size=$(du -sb -- "$path" 2>/dev/null | cut -f1 || printf '0')
        printf 'prune-wireless-modules: removing %s (%s bytes).\n' "$path" "${size:-0}"
        rm -rf -- "$path"
        removed_count=$((removed_count + 1))
        removed_bytes=$((removed_bytes + ${size:-0}))
    else
        printf 'prune-wireless-modules: already absent: %s.\n' "$path"
    fi
done
printf 'prune-wireless-modules: removed %d trees (%d bytes); kernel core and wired modules are retained.\n' \
    "$removed_count" "$removed_bytes"
