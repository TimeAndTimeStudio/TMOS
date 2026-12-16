#!/usr/bin/env bash
set -euo pipefail

# The same script also ships without the repository (live media/app bundles).
# Use the shared UI only when its complete runtime is available.
TMOS_UI_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ -f "$TMOS_UI_ROOT/build/with-cli-box.sh" && -f "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh" ]]; then
    source "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh"
    tma_ui_bootstrap 'TMOS FIRMWARE CLEANUP' "$TMOS_UI_ROOT" "$TMOS_LOG_ROOT/TMOS/helpers/prune-firmware.log" "$0" "$@"
    tma_ui_begin 'TMOS FIRMWARE CLEANUP'
    tma_plan_singleton "action-${BASHPID}-prune-firmware" 'TMOS FIRMWARE CLEANUP'
fi

firmware_root=${1:-/usr/lib/firmware}
wifi_policy=${2:-off}
gpu_policy=${3:-both}
bluetooth_policy=${4:-intel}
gpu_family=${5:-all}
network_policy=${6:-on}
audio_policy=${7:-on}
[[ $wifi_policy == on || $wifi_policy == off ]] || {
    printf 'prune-firmware: Wi-Fi policy must be on or off.\n' >&2; exit 2;
}
[[ $gpu_policy == both || $gpu_policy == amd || $gpu_policy == intel || $gpu_policy == none ]] || {
    printf 'prune-firmware: GPU policy must be both, amd, intel, or none.\n' >&2; exit 2;
}
[[ $bluetooth_policy == intel || $bluetooth_policy == off ]] || {
    printf 'prune-firmware: Bluetooth policy must be intel or off.\n' >&2; exit 2;
}
[[ $gpu_family == all || $gpu_family == adlp || $gpu_family == navi23 || $gpu_family == both ]] || {
    printf 'prune-firmware: GPU family must be all, adlp, navi23, or both.\n' >&2; exit 2;
}
[[ $network_policy == on || $network_policy == off ]] || {
    printf 'prune-firmware: network policy must be on or off.\n' >&2; exit 2;
}
[[ $audio_policy == on || $audio_policy == off ]] || {
    printf 'prune-firmware: audio policy must be on or off.\n' >&2; exit 2;
}
[[ -d $firmware_root ]] || {
    printf 'prune-firmware: firmware directory is missing: %s\n' "$firmware_root" >&2
    exit 1
}

printf 'prune-firmware: inspecting %s; keeping %s graphics (%s family), wired LAN and %s Bluetooth firmware (Wi-Fi %s).\n' \
    "$firmware_root" "$gpu_policy" "$gpu_family" "$bluetooth_policy" "$wifi_policy"
removed_count=0
removed_bytes=0

# Remove one path (file or directory) and keep the byte summary accurate.
remove_firmware() {
    local path=$1 size
    [[ -e $path || -L $path ]] || return 0
    size=$(du -sb -- "$path" 2>/dev/null | cut -f1 || printf '0')
    printf 'prune-firmware: removing %s (%s bytes).\n' "$path" "${size:-0}"
    rm -rf -- "$path"
    removed_count=$((removed_count + 1))
    removed_bytes=$((removed_bytes + ${size:-0}))
}

# Live media retains both GPU stacks. Installed systems can retain only the
# selected graphics vendor while preserving wired-network firmware.
while IFS= read -r -d '' entry; do
    [[ $wifi_policy == on ]] && continue
    case ${entry##*/} in
        amdgpu) [[ $gpu_policy == both || $gpu_policy == amd ]] && continue ;;
        i915|xe) [[ $gpu_policy == both || $gpu_policy == intel ]] && continue ;;
        # `intel/` is also used by non-GPU devices on some linux-firmware
        # releases, so keep it for every target rather than pruning it by GPU.
        intel) continue ;;
        sof|sof-tplg) [[ $audio_policy == off ]] || continue ;;
        rtl_nic|e1000e|bnx2|bnx2x|bnx2fc|qed|qed2|cxgb4|liquidio|mrvl|mlxsw|mellanox|cavium|nfp|qlogic|qla2xxx|tg3|bna|myri10ge|qlcnic|enic|hfi1|ice|i40e|iavf|ixgbe|igb|igc|e1000|atlantic|aquantia|realtek|r8169|r8125) [[ $network_policy == off ]] || continue ;;
    esac
    size=$(du -sb -- "$entry" 2>/dev/null | cut -f1 || printf '0')
    printf 'prune-firmware: removing %s (%s bytes).\n' "$entry" "${size:-0}"
    rm -rf -- "$entry"
    removed_count=$((removed_count + 1))
    removed_bytes=$((removed_bytes + ${size:-0}))
done < <(find "$firmware_root" -mindepth 1 -maxdepth 1 -print0)

# TMOS supports exactly two real GPUs: Intel N100 (ADL-N, i915) and AMD
# Radeon RX 6600 (Navi 23, amdgpu). Keep only the firmware those two need.
prune_gpu_family() {
    local dir=$1
    shift
    local path name pattern keep
    [[ -d $dir ]] || return 0
    while IFS= read -r -d '' path; do
        name=${path##*/}
        keep=0
        for pattern in "$@"; do
            # The patterns are fixed literals from this script, not user input.
            # shellcheck disable=SC2254
            case $name in $pattern) keep=1; break ;; esac
        done
        if ((keep == 0)); then
            remove_firmware "$path"
        fi
    done < <(find "$dir" -mindepth 1 -maxdepth 1 -print0)
}
amd_gpu_firmware_patterns=(
    'dimgrey_cavefish_*' 'beige_goby_*' 'gc_10_3_6_*' 'gc_10_3_7_*'
    'sdma_5_2_6*' 'sdma_5_2_7*' 'psp_13_0_10_*'
)
intel_gpu_firmware_patterns=( 'adlp_*' 'tgl_guc_70*' 'tgl_huc*' )
case $gpu_family in
    adlp)
        remove_firmware "$firmware_root/amdgpu"
        remove_firmware "$firmware_root/xe"
        prune_gpu_family "$firmware_root/i915" "${intel_gpu_firmware_patterns[@]}"
        ;;
    navi23)
        remove_firmware "$firmware_root/i915"
        remove_firmware "$firmware_root/xe"
        prune_gpu_family "$firmware_root/amdgpu" "${amd_gpu_firmware_patterns[@]}"
        ;;
    both)
        remove_firmware "$firmware_root/xe"
        prune_gpu_family "$firmware_root/i915" "${intel_gpu_firmware_patterns[@]}"
        prune_gpu_family "$firmware_root/amdgpu" "${amd_gpu_firmware_patterns[@]}"
        ;;
esac

# Bluetooth firmware: TMOS supports Intel Bluetooth only. Vendor Wi-Fi
# firmware lives in separate paths (rtw88/rtw89, ath10k/ath11k/ath12k,
# brcm/brcmfmac*, mediatek/mt76*), so removing the Bluetooth-only files never
# disables Wi-Fi. Intel Bluetooth files are intel/ibt-*.sfi and intel/ibt-*.ddc.
if [[ $bluetooth_policy == intel || $bluetooth_policy == off ]]; then
    remove_firmware "$firmware_root/rtl_bt"
    remove_firmware "$firmware_root/qca"
    for bt_glob in 'brcm/*.hcd' 'mediatek/*/BT_RAM_CODE_*' 'mediatek/BT_RAM_CODE_*' \
        'mrvl/*uart*' 'mrvl/btmrvl*'; do
        shopt -s nullglob
        for bt_file in "$firmware_root"/$bt_glob; do
            remove_firmware "$bt_file"
        done
        shopt -u nullglob
    done
fi
if [[ $bluetooth_policy == off ]]; then
    shopt -s nullglob
    for bt_file in "$firmware_root"/intel/ibt-*; do
        remove_firmware "$bt_file"
    done
    shopt -u nullglob
fi

if [[ $gpu_policy == amd || $gpu_policy == both ]]; then
    [[ -d $firmware_root/amdgpu ]] && \
        find "$firmware_root/amdgpu" -type f -print -quit | grep -q . || {
            printf 'prune-firmware: AMD GPU firmware is missing from %s\n' "$firmware_root" >&2
            exit 1
        }
fi
if [[ $gpu_policy == intel || $gpu_policy == both ]]; then
    intel_firmware_found=0
    for intel_dir in i915 xe; do
        if [[ -d $firmware_root/$intel_dir ]] && \
           find "$firmware_root/$intel_dir" -type f -print -quit | grep -q .; then
            intel_firmware_found=1
        fi
    done
    if ((intel_firmware_found == 0)); then
        printf 'prune-firmware: Intel graphics firmware is missing from %s\n' "$firmware_root" >&2
        exit 1
    fi
fi
if [[ $network_policy == on && ! -d $firmware_root/rtl_nic ]]; then
    printf 'prune-firmware: wired NIC firmware directory is missing from %s\n' "$firmware_root" >&2
    exit 1
fi
if [[ $audio_policy == off ]]; then
    remove_firmware "$firmware_root/intel/sof"
    remove_firmware "$firmware_root/intel/sof-tplg"
fi

if [[ $gpu_policy == none ]]; then
    printf 'prune-firmware: kept no GPU graphics (console-only profile), known wired-NIC firmware, and %s Bluetooth firmware.\n' "$bluetooth_policy"
else
    printf 'prune-firmware: kept %s GPU graphics (%s family), known wired-NIC firmware, and %s Bluetooth firmware.\n' "$gpu_policy" "$gpu_family" "$bluetooth_policy"
fi
printf 'prune-firmware: removed %d entries (%d bytes).\n' "$removed_count" "$removed_bytes"
