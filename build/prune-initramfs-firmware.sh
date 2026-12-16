#!/usr/bin/env bash
set -euo pipefail

# The same script also ships without the repository (live media/app bundles).
# Use the shared UI only when its complete runtime is available.
TMOS_UI_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ -f "$TMOS_UI_ROOT/build/with-cli-box.sh" && -f "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh" ]]; then
    source "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh"
    tma_ui_bootstrap 'TMOS INITRAMFS FIRMWARE CLEANUP' "$TMOS_UI_ROOT" "$TMOS_LOG_ROOT/TMOS/helpers/prune-initramfs-firmware.log" "$0" "$@"
    tma_ui_begin 'TMOS INITRAMFS FIRMWARE CLEANUP'
    tma_plan_singleton "action-${BASHPID}-prune-initramfs-firmware" 'TMOS INITRAMFS FIRMWARE CLEANUP'
fi

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
image=$(realpath "${1:?initramfs path required}")
[[ -s $image ]] || { printf 'prune-initramfs-firmware: image is missing: %s\n' "$image" >&2; exit 1; }
for tool in lsinitrd cpio zstd; do
    command -v "$tool" >/dev/null || {
        printf 'prune-initramfs-firmware: required tool is missing: %s\n' "$tool" >&2
        exit 1
    }
done

tmp_parent="${TMOS_DATA_ROOT:?}/work/TMOS/tmp"
mkdir -p "$tmp_parent"
work=$(mktemp -d "$tmp_parent/tmos-initrd-firmware.XXXXXX")
archive_tmp="$image.pruned.$$"
cleanup() { rm -rf -- "$work" "$archive_tmp"; }
trap cleanup EXIT
mkdir -p "$work/early" "$work/main"
build_owner="$(id -u):$(id -g)"

# Keep a possible early CPU-microcode CPIO separately; lsinitrd intentionally
# unpacks the normal initramfs and early CPIO in separate modes.
early_status=0
(cd "$work/early" && sudo lsinitrd --unpackearly "$image" >/dev/null 2>&1) || early_status=$?
sudo chown -R "$build_owner" "$work/early"
if ((early_status != 0)) && [[ -z $(find "$work/early" -mindepth 1 -print -quit) ]]; then
    # Fedora initramfs images without early CPU microcode return 6 here; the
    # main archive is still valid and is checked independently below.
    printf 'prune-initramfs-firmware: no early microcode archive (lsinitrd exit %s).\n' "$early_status"
fi
main_status=0
(cd "$work/main" && sudo lsinitrd --unpack "$image" >/dev/null 2>&1) || main_status=$?
sudo chown -R "$build_owner" "$work/main"
if ((main_status != 0)); then
    printf 'prune-initramfs-firmware: cannot unpack main initramfs archive (lsinitrd exit %s).\n' "$main_status" >&2
    exit "$main_status"
fi
[[ -d $work/main/usr/lib/firmware ]] || {
    printf 'prune-initramfs-firmware: image has no /usr/lib/firmware tree.\n' >&2
    exit 1
}
bash "$ROOT/build/prune-firmware.sh" "$work/main/usr/lib/firmware" off none off all off off

# The live installer is TTY-only/offline: the dracut hostonly pass may still
# pull audio, network or GPU modules from the build host. Remove them from the
# final archive and refresh the module index.
if [[ -d $work/main/usr/lib/modules ]]; then
    for relative in kernel/sound kernel/drivers/soundwire kernel/drivers/net \
                    kernel/drivers/gpu/drm/amd/amdgpu kernel/drivers/gpu/drm/i915; do
        find "$work/main/usr/lib/modules" -type d -path "*/$relative" \
            -prune -exec rm -rf {} + 2>/dev/null || true
    done
    for kernel_tree in "$work/main"/usr/lib/modules/*; do
        [[ -d $kernel_tree ]] || continue
        depmod -b "$work/main" "${kernel_tree##*/}" >/dev/null 2>&1 || true
    done
fi
# Strip large tools/modules never used in the live initramfs to cut USB read time.
rm -f "$work/main/usr/bin/vi" \
      "$work/main/usr/bin/xfs_repair" \
      "$work/main/usr/bin/xfs_db" \
      "$work/main/usr/bin/btrfs" \
      "$work/main/usr/sbin/e2fsck" \
      "$work/main/usr/sbin/fsck.ext2" \
      "$work/main/usr/sbin/fsck.ext3" \
      "$work/main/usr/sbin/fsck.ext4" \
      "$work/main/usr/sbin/resize2fs" \
      "$work/main/usr/sbin/tune2fs" \
      "$work/main/usr/sbin/dumpe2fs" \
      "$work/main/usr/lib64/ossl-modules/fips.so" 2>/dev/null || true
if [[ -d $work/main/usr/share/terminfo ]]; then
    find "$work/main/usr/share/terminfo" -type f \
        ! -name 'linux' ! -name 'vt100' ! -name 'vt220' ! -name 'xterm*' \
        -delete 2>/dev/null || true
fi

main_archive="$work/main.cpio.zst"
(
    cd "$work/main"
    find . -print0 | cpio --null --create --format=newc --owner=0:0 --reproducible 2>/dev/null \
        | zstd -q -19 -T0 -c >"$main_archive"
)

early_file=$(find "$work/early" -mindepth 1 ! -type d -print -quit)
if [[ -n $early_file ]]; then
    early_archive="$work/early.cpio"
    (
        cd "$work/early"
        find . -print0 | cpio --null --create --format=newc --owner=0:0 --reproducible 2>/dev/null \
            >"$early_archive"
    )
    cat "$early_archive" "$main_archive" >"$archive_tmp"
else
    cp "$main_archive" "$archive_tmp"
fi
mv -f -- "$archive_tmp" "$image"
printf 'Pruned initramfs firmware and modules for the TTY-only live media.\n'
