#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD REFRESH LIVE INSTALLER' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD REFRESH LIVE INSTALLER'
tma_plan_singleton "action-${BASHPID}-refresh-live-installer" 'TMOS BUILD REFRESH LIVE INSTALLER'
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
IMAGE="$TMOS_TMOS_OUTPUT_ROOT/iso/stage/images/LiveOS/rootfs.squashfs"
TOOLS="$TMOS_TOOLS_ROOT/squashfs-tools/root"
export LD_LIBRARY_PATH="$TOOLS/usr/lib64:$TOOLS/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
SQUASHFS_CAT=$(command -v sqfscat || true)
UNSQUASHFS=$(command -v unsquashfs || true)
MKSQUASHFS=$(command -v mksquashfs || true)
SQUASHFS_CAT=${SQUASHFS_CAT:-$TOOLS/usr/bin/sqfscat}
UNSQUASHFS=${UNSQUASHFS:-$TOOLS/usr/bin/unsquashfs}
MKSQUASHFS=${MKSQUASHFS:-$TOOLS/usr/bin/mksquashfs}
for tool in "$SQUASHFS_CAT" "$UNSQUASHFS" "$MKSQUASHFS"; do
    [[ -x $tool ]] || { printf 'refresh-live-installer: missing tool %s\n' "$tool" >&2; exit 1; }
done
[[ -s $IMAGE ]] || { echo 'refresh-live-installer: live root image is missing.' >&2; exit 1; }
work=$(mktemp -d "$TMOS_TMOS_OUTPUT_ROOT/iso/refresh-live.XXXXXX")
trap 'chmod -R u+w "$work" 2>/dev/null || true; rm -rf -- "$work"' EXIT
sources=(
    "$TMOS_TOOLS_ROOT/installer/tt-installer"
    "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-target"
    "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-dnf-progress.sh"
    "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-mount-media"
    "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-wait-display"
    "$ROOT/runtime/config/live-root/etc/systemd/system/tt-installer.service"
    "$ROOT/runtime/config/live-root/usr/libexec/tt-live-hardware-ready"
    "$ROOT/runtime/config/live-root/etc/systemd/system/tt-live-hardware-ready.service"
    "$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos-installer/tmos-installer.script"
)
paths=(usr/bin/tt-installer usr/libexec/tt-install-target usr/libexec/tt-install-dnf-progress.sh usr/libexec/tt-mount-media usr/libexec/tt-wait-display usr/lib/systemd/system/tt-installer.service usr/libexec/tt-live-hardware-ready usr/lib/systemd/system/tt-live-hardware-ready.service usr/share/plymouth/themes/tmos-installer/tmos-installer.script)
mkdir "$work/expected"
changed=0
for i in "${!sources[@]}"; do
    [[ -s ${sources[i]} ]] || { printf 'Missing installer source: %s\n' "${sources[i]}" >&2; exit 1; }
    cp "${sources[i]}" "$work/expected/$i"
    if [[ ${paths[i]} == */tt-installer.service && ${TT_SERIAL_CONSOLE:-0} == 1 ]]; then
        sed -i -e 's#TTYPath=/dev/tty1#TTYPath=/dev/ttyS0#' -e 's#getty@tty1.service#serial-getty@ttyS0.service#g' "$work/expected/$i"
    fi
    if ! "$SQUASHFS_CAT" "$IMAGE" "${paths[i]}" >"$work/embedded" 2>/dev/null || ! cmp -s "$work/expected/$i" "$work/embedded"; then
        printf 'Refreshing Live installer: %s\n' "${paths[i]}"
        changed=1
    fi
done
if "$SQUASHFS_CAT" "$IMAGE" usr/libexec/tt-installer-console >"$work/embedded" 2>/dev/null; then
    printf 'Removing obsolete serial output wrapper from Live installer.\n'
    changed=1
fi
((changed)) || { echo 'Live installer matches current sources.'; exit 0; }
"$UNSQUASHFS" -no-progress -no-xattrs -d "$work/root" "$IMAGE"
chmod -R u+w "$work/root"
rm -f "$work/root/usr/libexec/tt-installer-console"
for i in "${!sources[@]}"; do
    mode=0755
    [[ ${paths[i]} == *.service ]] && mode=0644
    install -D -m "$mode" "$work/expected/$i" "$work/root/${paths[i]}"
done
"$MKSQUASHFS" "$work/root" "$work/rootfs.squashfs" -noappend -all-root -comp zstd -Xcompression-level 15 -b 1M -processors "${TT_SQUASHFS_CPUS:-4}" -no-progress
for i in "${!sources[@]}"; do
    "$SQUASHFS_CAT" "$work/rootfs.squashfs" "${paths[i]}" >"$work/embedded"
    cmp "$work/expected/$i" "$work/embedded"
done
mv -f "$work/rootfs.squashfs" "$IMAGE"
echo 'Live installer updated and embedded files verified.'
