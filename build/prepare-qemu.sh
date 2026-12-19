#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD PREPARE QEMU' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD PREPARE QEMU'
tma_plan_singleton "action-${BASHPID}-prepare-qemu" 'TMOS BUILD PREPARE QEMU'

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
RPM_DIR="$TMOS_TMOS_OUTPUT_ROOT/rpms"
DEST="$TMOS_WORK_ROOT/TMOS/qemu-runtime"

command -v rpmkeys >/dev/null || { printf 'prepare-qemu: rpmkeys is required.\n' >&2; exit 1; }
command -v rpm2cpio >/dev/null || { printf 'prepare-qemu: rpm2cpio is required.\n' >&2; exit 1; }
command -v cpio >/dev/null || { printf 'prepare-qemu: cpio is required.\n' >&2; exit 1; }
[[ -d "$RPM_DIR" ]] || { printf 'prepare-qemu: no out/rpms directory.\n' >&2; exit 1; }

shopt -s nullglob
rpms=("$RPM_DIR"/*.rpm)
(( ${#rpms[@]} > 0 )) || { printf 'prepare-qemu: no RPMs to extract.\n' >&2; exit 1; }
mkdir -p "$DEST"
for package in "${rpms[@]}"; do
    rpmkeys --checksig "$package"
    (cd "$DEST" && rpm2cpio "$package" | cpio -idmu --quiet)
done

[[ -x "$DEST/usr/bin/qemu-system-x86_64" ]] || {
    printf 'prepare-qemu: qemu-system-x86_64 is missing from the RPM payload.\n' >&2
    exit 1
}
[[ -r "$DEST/usr/share/edk2/ovmf/OVMF_CODE.fd" && \
   -r "$DEST/usr/share/edk2/ovmf/OVMF_VARS.fd" ]] || {
    printf 'prepare-qemu: OVMF firmware is missing from the RPM payload.\n' >&2
    exit 1
}
printf 'Prepared QEMU and OVMF under %s\n' "$DEST"
