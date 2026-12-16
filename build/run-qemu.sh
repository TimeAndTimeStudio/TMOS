#!/usr/bin/env bash
set -euo pipefail

# The same script also ships without the repository (live media/app bundles).
# Use the shared UI only when its complete runtime is available.
TMOS_UI_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ -f "$TMOS_UI_ROOT/build/with-cli-box.sh" && -f "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh" ]]; then
    source "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh"
    tma_ui_bootstrap 'TMOS QEMU' "$TMOS_UI_ROOT" "$TMOS_LOG_ROOT/TMOS/helpers/run-qemu.log" "$0" "$@"
    tma_ui_begin 'TMOS QEMU'
    tma_plan_singleton "action-${BASHPID}-run-qemu" 'TMOS QEMU'
fi

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/config/release.conf"
QEMU=${QEMU_BIN:-$(command -v qemu-system-x86_64 || true)}
IMAGE="$TMOS_TMOS_OUTPUT_ROOT/usb/tmos-$DISTRO_VERSION-x86_64.img"
DISK=${1:-$TMOS_TMOS_OUTPUT_ROOT/iso/qemu-user-vda.raw}
CODE="$TMOS_WORK_ROOT/TMOS/qemu-runtime/usr/share/edk2/ovmf/OVMF_CODE.fd"
VARS_TEMPLATE="$TMOS_WORK_ROOT/TMOS/qemu-runtime/usr/share/edk2/ovmf/OVMF_VARS.fd"
VARS=${TT_QEMU_VARS:-$TMOS_TMOS_OUTPUT_ROOT/iso/OVMF_VARS-user-test.fd}
CORES=${TT_QEMU_CORES:-6}
MEMORY=${TT_QEMU_MEMORY:-4096}

for path in "$QEMU" "$IMAGE" "$DISK" "$CODE" "$VARS_TEMPLATE"; do
    [[ -r "$path" ]] || { printf 'run-qemu: required file is missing: %s\n' "$path" >&2; exit 1; }
done
[[ $CORES =~ ^[1-9][0-9]*$ && $MEMORY =~ ^[0-9]+$ ]] || {
    printf 'run-qemu: TT_QEMU_CORES and TT_QEMU_MEMORY must be positive integers.\n' >&2
    exit 1
}
if [[ ! -s "$VARS" ]]; then
    cp "$VARS_TEMPLATE" "$VARS"
fi

[[ -r /dev/kvm && -w /dev/kvm ]] || {
    printf 'run-qemu: KVM is unavailable; refusing to start a slow TCG VM.\n' >&2
    exit 1
}
accel=kvm
printf 'Starting TMOS (Time Mini OS) with %s vCPUs, %s MiB RAM, and %s acceleration.\n' \
    "$CORES" "$MEMORY" "$accel"
exec "$QEMU" -machine "q35,accel=$accel" -cpu max -smp "$CORES" -m "$MEMORY" \
    -name 'TMOS (Time Mini OS)' -display gtk,gl=off -device virtio-vga \
    -drive "if=pflash,format=raw,readonly=on,file=$CODE" \
    -drive "if=pflash,format=raw,file=$VARS" \
    -drive "if=virtio,format=raw,file=$DISK" \
    -device qemu-xhci,id=usb \
    -drive "if=none,id=installer,format=raw,readonly=on,file=$IMAGE" \
    -device usb-storage,bus=usb.0,drive=installer,bootindex=1 \
    -boot menu=on -nic user,model=e1000
