#!/usr/bin/env bash
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
source "$ROOT/App/TMB/scripts/tma_ui.sh"
IMAGE=${QEMU_BOOT_IMAGE:-$TMOS_TMOS_OUTPUT_ROOT/usb/tmos-qemu-boot-test.img}
LOG=${QEMU_BOOT_LOG:-$TMOS_LOG_ROOT/TMOS/qemu/boot-smoke.log}
image_built=0

if [[ ${QEMU_BOOT_SKIP_BUILD:-0} != 1 ]]; then
    TT_SERIAL_CONSOLE=1 USB_IMAGE_OUTPUT="$IMAGE" "$ROOT/build/build-initramfs.sh"
    TT_SERIAL_CONSOLE=1 "$ROOT/build/build-live-root.sh"
    TMOS_SKIP_FFMPEG_BUILD=${TMOS_SKIP_FFMPEG_BUILD:-0} \
        TT_SERIAL_CONSOLE=1 USB_IMAGE_OUTPUT="$IMAGE" "$ROOT/build/build-usb.sh"
    image_built=1
fi
[[ -s $IMAGE ]] || { printf 'boot-smoke: installer image is missing: %s\n' "$IMAGE" >&2; exit 1; }
cleanup() {
    if ((image_built)); then rm -f "$IMAGE" "$IMAGE.sha256"; fi
}
trap cleanup EXIT
QEMU_BOOT_IMAGE="$IMAGE" QEMU_BOOT_LOG="$LOG" node "$ROOT/tests/qemu/boot-smoke.cjs"
