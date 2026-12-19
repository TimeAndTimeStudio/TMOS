#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD STAGE LIVE HARDWARE' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD STAGE LIVE HARDWARE'
tma_plan_singleton "action-${BASHPID}-stage-live-hardware" 'TMOS BUILD STAGE LIVE HARDWARE'
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
ROOTFS=${1:?live root directory required}
KERNEL=${2:?kernel version required}
SOURCE="/usr/lib/modules/$KERNEL"
[[ -d $SOURCE/kernel && -s $SOURCE/modules.builtin ]] || {
    echo "stage-live-hardware: Fedora kernel modules are missing for $KERNEL" >&2; exit 1;
}
DEST="$ROOTFS/usr/lib/modules/$KERNEL"
mkdir -p "$DEST" "$ROOTFS/usr/lib/firmware"
# Retain Fedora module bytes/signatures; do not copy third-party extra/weak-
# updates trees or development build/source links.
cp -a "$SOURCE/kernel" "$DEST/"
rm -rf "$DEST/kernel/drivers/gpu/drm/nouveau"
bash "$ROOT/build/prune-wireless-modules.sh" "$DEST/kernel"
for metadata in "$SOURCE"/modules.*; do
    [[ -f $metadata ]] && cp -a "$metadata" "$DEST/"
done
# build-live-root has already extracted firmware from the target Fedora RPMs.
# Never overlay it with firmware from the build host's unrelated installation.
[[ -d "$ROOTFS/usr/lib/firmware" ]] || {
    echo 'stage-live-hardware: target Fedora firmware RPMs are missing from the live root.' >&2; exit 1;
}
bash "$ROOT/build/prune-firmware.sh" "$ROOTFS/usr/lib/firmware" off both off
depmod -b "$ROOTFS" "$KERNEL"
[[ -s $DEST/modules.dep ]] && grep -Eq '(^|/)amdgpu\.ko(\.(xz|zst))?:' "$DEST/modules.dep" || {
    echo 'stage-live-hardware: AMD graphics driver amdgpu is missing.' >&2; exit 1;
}
[[ -s $DEST/modules.dep ]] && grep -Eq '(^|/)i915\.ko(\.(xz|zst))?:' "$DEST/modules.dep" || {
    echo 'stage-live-hardware: Intel graphics driver i915 is missing.' >&2; exit 1;
}
[[ -s $DEST/kernel/drivers/net/ethernet/realtek/r8169.ko.xz || \
   -s $DEST/kernel/drivers/net/ethernet/realtek/r8169.ko.zst || \
   -s $DEST/kernel/drivers/net/ethernet/realtek/r8169.ko ]] || {
    echo 'stage-live-hardware: Realtek r8169 is missing.' >&2; exit 1;
}
[[ -d $ROOTFS/usr/lib/firmware/rtl_nic ]] || {
    echo 'stage-live-hardware: wired-network firmware directory is missing.' >&2; exit 1;
}
printf 'Staged Fedora-signed kernel modules and firmware for live kernel %s\n' "$KERNEL"
