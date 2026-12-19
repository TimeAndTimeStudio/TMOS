#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD BUILD LIVE ROOT' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD LIVE ROOT'
tma_plan_singleton "action-${BASHPID}-build-live-root" 'TMOS BUILD BUILD LIVE ROOT'
LIVE_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $LIVE_STAGE ]]; then
    tma_progress_phase "$LIVE_STAGE" live-extract 'Extract installer RPM payload' 1
    tma_progress_phase "$LIVE_STAGE" live-hardware 'Stage boot hardware support' 1
    tma_progress_phase "$LIVE_STAGE" live-config 'Configure live root filesystem' 1
    tma_progress_phase "$LIVE_STAGE" live-clean 'Remove temporary build files' 1
    tma_progress_phase "$LIVE_STAGE" live-compress 'Compress live root image' 1
fi

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
OUT="$TMOS_TMOS_OUTPUT_ROOT/iso"
PAYLOAD="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload/live-rpms"
ROOTFS="$OUT/live-root"
PKGROOT="$OUT/live-root-package"
ARCHIVE="$OUT/live-root-package.cpio"
IMAGE="$OUT/stage/images/LiveOS/rootfs.squashfs"
SQUASHFS_ROOT="$TMOS_TOOLS_ROOT/squashfs-tools/root"
SQUASHFS_BIN=${MKSQUASHFS:-$(command -v mksquashfs || true)}
KEY="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload/keys/RPM-GPG-KEY-fedora-${TMOS_FEDORA_RELEASE:-44}-primary"
CA_BUNDLE=/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem

for tool in rpm2cpio cpio rpmkeys iconvconfig; do
    command -v "$tool" >/dev/null || { printf 'build-live-root: missing %s\n' "$tool" >&2; exit 1; }
done
if [[ -z "$SQUASHFS_BIN" && -x "$SQUASHFS_ROOT/usr/bin/mksquashfs" ]]; then
    SQUASHFS_BIN="$SQUASHFS_ROOT/usr/bin/mksquashfs"
fi
[[ -x "$SQUASHFS_BIN" ]] || {
    printf 'build-live-root: run build/resolve-squashfs-tools.sh to provide mksquashfs.\n' >&2
    exit 1
}
[[ -d "$PAYLOAD" && -s "$KEY" && -s "$CA_BUNDLE" ]] || {
    echo 'build-live-root: RPM payload, Fedora signing key, or generated Fedora CA bundle is missing.' >&2
    exit 1
}
node "$ROOT/build/generate-installer-splash.cjs"
PLYMOUTH_THEME="$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos-installer"
PLYMOUTH_BGRT_THEME="$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos-installer-bgrt"
mapfile -t rpms < <(find "$PAYLOAD" -maxdepth 1 -type f -name '*.rpm' -print | sort)
((${#rpms[@]} > 0)) || { echo 'build-live-root: no RPMs found.' >&2; exit 1; }
bash "$ROOT/build/verify-fedora-rpm-signatures.sh" "$KEY" "${rpms[@]}"

chmod -R u+w "$ROOTFS" 2>/dev/null || true
chmod -R u+w "$PKGROOT" 2>/dev/null || true
rm -rf "$ROOTFS" "$PKGROOT"
mkdir -p "$ROOTFS" "$PKGROOT"
for pkg in "${rpms[@]}"; do
    chmod -R u+w "$PKGROOT" 2>/dev/null || true
    rm -rf "$PKGROOT"
    mkdir -p "$PKGROOT"
    rpm2cpio "$pkg" >"$ARCHIVE"
    (cd "$PKGROOT" && cpio -idm --quiet --no-absolute-filenames <"$ARCHIVE")
    chmod -R u+rwX "$PKGROOT"
    node "$ROOT/build/merge-rpm-tree.cjs" "$PKGROOT" "$ROOTFS"
    extracted=$(( ${extracted:-0} + 1 ))
    [[ -z $LIVE_STAGE ]] || tma_progress_update "$LIVE_STAGE" live-extract \
        "$extracted" "${#rpms[@]}" rpms counter
done
chmod -R u+w "$PKGROOT" 2>/dev/null || true
rm -rf "$PKGROOT" "$ARCHIVE"

# The live installer runs the same plymouthd as the installed system and would
# otherwise crash on the stock Fedora script plugin. Replace the freshly
# extracted script.so with the patched binary built by
# build-plymouth-script-plugin.sh (checksum verified) so the installer's own
# splash survives.
patched_plugin="$TMOS_WORK_ROOT/TMOS/plymouth-patched/script.so"
if [[ -s $patched_plugin && -s $patched_plugin.sha256 ]]; then
    (cd "$(dirname "$patched_plugin")" && sha256sum --check --status script.so.sha256) || {
        echo 'build-live-root: patched Plymouth script plugin failed its checksum check.' >&2
        exit 1
    }
    [[ -s "$ROOTFS/usr/lib64/plymouth/script.so" ]] && \
        chmod u+w "$ROOTFS/usr/lib64/plymouth/script.so"
    cp -f "$patched_plugin" "$ROOTFS/usr/lib64/plymouth/script.so"
    chmod 0755 "$ROOTFS/usr/lib64/plymouth/script.so"
    echo 'build-live-root: installed the patched Plymouth script plugin for the live installer.'
else
    echo 'build-live-root: patched Plymouth script plugin artifact is missing; run Build Plymouth script plugin first.' >&2
    exit 1
fi

# Drivers used after switch-root must match the boot kernel exactly.
kernel_version=$(rpm -q --qf '%{VERSION}-%{RELEASE}.%{ARCH}\n' kernel-core | sort -V | tail -n 1)
bash "$ROOT/build/stage-live-hardware.sh" "$ROOTFS" "$kernel_version"
install -D -m 0644 "$ROOT/runtime/config/gpu-policy/live/etc/modprobe.d/tmos-gpu-policy.conf" \
    "$ROOTFS/etc/modprobe.d/tmos-gpu-policy.conf"

# TMOS does not support virtual-machine GPUs in the live media either.
echo 'build-live-root: removing virtual-machine GPU drivers from the live root.'
for module_dir in "$ROOTFS"/usr/lib/modules/*/kernel/drivers/gpu/drm; do
    [[ -d $module_dir ]] || continue
    rm -rf "$module_dir/virtio" "$module_dir/vmwgfx" "$module_dir/qxl" \
           "$module_dir/vboxvideo"
    rm -f "$module_dir/tiny/bochs.ko"* "$module_dir/tiny/cirrus.ko"*
done
rm -f "$ROOTFS"/usr/lib64/dri/virtio_gpu_dri.so \
      "$ROOTFS"/usr/lib64/dri/vmwgfx_dri.so \
      "$ROOTFS"/usr/lib64/dri/qxl_dri.so \
      "$ROOTFS"/usr/lib64/dri/bochs_dri.so \
      "$ROOTFS"/usr/lib64/dri/cirrus_dri.so \
      "$ROOTFS"/usr/lib64/dri/virtio_gpu_drv_video.so
cat >"$ROOTFS/etc/modprobe.d/99-tmos-no-vm-gpu.conf" <<'NO_VM_GPU'
blacklist virtio_gpu
blacklist vmwgfx
blacklist qxl
blacklist vboxvideo
blacklist bochs
blacklist cirrus
blacklist cirrus_qemu
blacklist hyperv
blacklist vkms
NO_VM_GPU
if command -v depmod >/dev/null 2>&1; then
    depmod -b "$ROOTFS" "$kernel_version" >/dev/null 2>&1 || true
fi
[[ -z $LIVE_STAGE ]] || tma_progress_update "$LIVE_STAGE" live-hardware 1 1 tasks counter

node "$ROOT/build/generate-branding.cjs"
node "$ROOT/build/prune-branding.cjs"
cp -a "$TMOS_WORK_ROOT/TMOS/branding-root/." "$ROOTFS/"
cp -a "$ROOT/runtime/config/branding/." "$ROOTFS/"
chmod 0755 "$ROOTFS/usr/libexec/tmos-apply-branding"
bash "$ROOTFS/usr/libexec/tmos-apply-branding" "$ROOTFS"

# The live installer runs with LANG=C.UTF-8 and has no documentation UI.
# Remove translations and reference manuals to keep the downloadable ISO small;
# preserve /usr/share/licenses for package license notices.
rm -rf "$ROOTFS/usr/share/locale" "$ROOTFS/usr/share/man" "$ROOTFS/usr/share/info" \
    "$ROOTFS/usr/share/doc"

install -D -m 0755 "$TMOS_TOOLS_ROOT/installer/tt-installer" "$ROOTFS/usr/bin/tt-installer"
install -D -m 0755 "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-mount-media" "$ROOTFS/usr/libexec/tt-mount-media"
install -D -m 0755 "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-wait-display" "$ROOTFS/usr/libexec/tt-wait-display"
install -D -m 0755 "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-target" "$ROOTFS/usr/libexec/tt-install-target"
install -D -m 0755 "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-dnf-progress.sh" "$ROOTFS/usr/libexec/tt-install-dnf-progress.sh"
install -D -m 0644 "$ROOT/config/repos/fedora-direct.repo" "$ROOTFS/etc/yum.repos.d/fedora-direct.repo"
install -D -m 0644 "$KEY" "$ROOTFS/etc/pki/rpm-gpg/RPM-GPG-KEY-fedora-${TMOS_FEDORA_RELEASE:-44}-primary"
install -D -m 0644 "$CA_BUNDLE" "$ROOTFS/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem"
# GPL compliance: ship the project licence with the binaries it covers.
install -D -m 0644 "$ROOT/LICENSE" "$ROOTFS/usr/share/licenses/tmos/LICENSE"
install -D -m 0644 "$ROOT/runtime/config/live-root/etc/systemd/system/tt-media-mount.service" "$ROOTFS/usr/lib/systemd/system/tt-media-mount.service"
install -D -m 0644 "$ROOT/runtime/config/live-root/etc/plymouth/plymouthd.conf" "$ROOTFS/etc/plymouth/plymouthd.conf"
install -D -m 0644 "$PLYMOUTH_THEME/tmos-installer.plymouth" \
    "$ROOTFS/usr/share/plymouth/themes/tmos-installer/tmos-installer.plymouth"
install -D -m 0644 "$PLYMOUTH_THEME/tmos-installer.script" \
    "$ROOTFS/usr/share/plymouth/themes/tmos-installer/tmos-installer.script"
install -D -m 0644 "$PLYMOUTH_THEME/"*.png \
    "$ROOTFS/usr/share/plymouth/themes/tmos-installer/"
# The BGRT two-step theme is the live default: keep its files on the live root
# too, so plymouthd can reload the selected theme after switch-root and
# plymouth-set-default-theme resolves without the initramfs.
install -D -m 0644 "$PLYMOUTH_BGRT_THEME/tmos-installer-bgrt.plymouth" \
    "$ROOTFS/usr/share/plymouth/themes/tmos-installer-bgrt/tmos-installer-bgrt.plymouth"
install -D -m 0644 "$PLYMOUTH_BGRT_THEME/"*.png \
    "$ROOTFS/usr/share/plymouth/themes/tmos-installer-bgrt/"
iconvconfig --prefix="$ROOTFS" -o "$ROOTFS/usr/lib64/gconv/gconv-modules.cache" \
    --nostdlib /usr/lib64/gconv
# Rootless RPM extraction does not run %post (update-crypto-policies), leaving
# /etc/crypto-policies/back-ends empty. Seed the DEFAULT policy so rpm-sequoia
# and OpenSSL/GnuTLS in the live installer always have valid crypto policies.
if [[ -d "$ROOTFS/usr/share/crypto-policies/back-ends/DEFAULT" ]]; then
    mkdir -p "$ROOTFS/etc/crypto-policies/back-ends" "$ROOTFS/etc/crypto-policies/state"
    cp -a "$ROOTFS/usr/share/crypto-policies/back-ends/DEFAULT/." "$ROOTFS/etc/crypto-policies/back-ends/"
    printf 'DEFAULT\n' >"$ROOTFS/etc/crypto-policies/config"
    printf 'DEFAULT\n' >"$ROOTFS/etc/crypto-policies/state/current"
fi
# Disable swap activation and RAM-backed swap in the live installer.
cp -a "$ROOT/runtime/config/no-swap/." "$ROOTFS/"
cp -a "$ROOT/runtime/config/power-key/." "$ROOTFS/"
install -D -m 0644 "$ROOT/runtime/config/live-root/etc/systemd/system/tt-installer.service" "$ROOTFS/usr/lib/systemd/system/tt-installer.service"
install -D -m 0644 "$ROOT/runtime/config/live-root/etc/systemd/system/plymouth-quit.service.d/10-tmos-installer-delay.conf" "$ROOTFS/etc/systemd/system/plymouth-quit.service.d/10-tmos-installer-delay.conf"
install -D -m 0644 "$ROOT/runtime/config/live-root/etc/systemd/system.conf.d/10-tmos-quiet.conf" "$ROOTFS/etc/systemd/system.conf.d/10-tmos-quiet.conf"
if [[ ${TT_SERIAL_CONSOLE:-0} == 1 ]]; then
    sed -i \
        -e 's#TTYPath=/dev/tty1#TTYPath=/dev/ttyS0#' \
        -e 's#getty@tty1.service#serial-getty@ttyS0.service#g' \
        "$ROOTFS/usr/lib/systemd/system/tt-installer.service"
fi
mkdir -p "$ROOTFS/etc/systemd/system/multi-user.target.wants" \
    "$ROOTFS/etc/systemd/system/sockets.target.wants" "$ROOTFS/etc/systemd/system" \
    "$ROOTFS/etc" "$ROOTFS/var/lib/systemd" "$ROOTFS/var/log" "$ROOTFS/run" "$ROOTFS/tmp"
ln -sfn /usr/lib/systemd/system/multi-user.target "$ROOTFS/etc/systemd/system/default.target"
ln -sfn /usr/lib/systemd/system/tt-installer.service "$ROOTFS/etc/systemd/system/multi-user.target.wants/tt-installer.service"
ln -sfn /usr/lib/systemd/system/tt-media-mount.service "$ROOTFS/etc/systemd/system/multi-user.target.wants/tt-media-mount.service"
ln -sfn /usr/lib/systemd/system/plymouth-quit.service "$ROOTFS/etc/systemd/system/multi-user.target.wants/plymouth-quit.service"
ln -sfn /usr/lib/systemd/system/plymouth-quit-wait.service "$ROOTFS/etc/systemd/system/multi-user.target.wants/plymouth-quit-wait.service"
# RPM scriptlets normally install these D-Bus aliases and socket enablement;
# the rootless live-root assembly extracts payload files without running them.
ln -sfn /usr/lib/systemd/system/dbus-broker.service "$ROOTFS/etc/systemd/system/dbus.service"
ln -sfn /usr/lib/systemd/system/dbus.socket \
    "$ROOTFS/etc/systemd/system/sockets.target.wants/dbus.socket"
# The initrd already carries these mounts across switch-root; attempting to
# mount them a second time makes local-fs.target fail in the live system.
for unit in dev-hugepages.mount dev-mqueue.mount sys-kernel-debug.mount \
    sys-kernel-tracing.mount sys-fs-fuse-connections.mount tmp.mount; do
    ln -sfn /dev/null "$ROOTFS/etc/systemd/system/$unit"
done
: >"$ROOTFS/etc/machine-id"
printf 'tmos-live\n' >"$ROOTFS/etc/hostname"
chmod 1777 "$ROOTFS/tmp"
[[ -z $LIVE_STAGE ]] || tma_progress_update "$LIVE_STAGE" live-config 2 2 tasks counter

# RPM archives preserve setuid bits, but rootless extraction gives their files
# the build user's uid. A setuid executable would therefore drop a root caller
# to that uid (not uid 0); remove privilege bits from this root-only live image.
find "$ROOTFS" -type f -perm /6000 -exec chmod u-s,g-s {} +

# TTY-only live media: no GPU firmware in the live root either. The live policy
# blacklists amdgpu/i915, and the installer detects the install target from PCI
# IDs, so nothing on the live side needs GPU firmware.
bash "$ROOT/build/prune-firmware.sh" "$ROOTFS/usr/lib/firmware" off none off all off off

# TTY-only offline live media: no audio stack or SOF firmware. The installed
# target keeps its own audio modules/firmware from the offline RPM payload.
for audio_tree in \
    "$ROOTFS/usr/lib/modules/$kernel_version/kernel/sound" \
    "$ROOTFS/usr/lib/modules/$kernel_version/kernel/drivers/soundwire"; do
    [[ ! -e $audio_tree ]] || rm -rf "$audio_tree"
done
if [[ -d $ROOTFS/usr/lib/firmware/intel ]]; then
    find "$ROOTFS/usr/lib/firmware/intel" -maxdepth 1 -type d -name 'sof*' \
        -exec rm -rf {} + 2>/dev/null || true
fi
# Offline live media: no network drivers at all. The installed target keeps its
# own network modules/firmware from the offline RPM payload.
rm -rf "$ROOTFS/usr/lib/modules/$kernel_version/kernel/drivers/net"
# Live USB uses simpledrm only: drop every native/VM GPU driver from the live
# root as well. The target's installed initramfs keeps its selected GPU.
drm_root="$ROOTFS/usr/lib/modules/$kernel_version/kernel/drivers/gpu/drm"
for gpu_rel in amd i915 xe nouveau radeon ast mgag200 udl gud vgem virtio qxl \
               vmwgfx vboxvideo hyperv vkms cirrus gma500; do
    rm -rf "$drm_root/$gpu_rel"
done
find "$drm_root/tiny" -maxdepth 1 -type f ! -name 'simpledrm.ko*' -delete 2>/dev/null || true
depmod -b "$ROOTFS" "$kernel_version" >/dev/null 2>&1 || true

# The lower layer is mounted read-only; all runtime changes live in tmpfs.
mkdir -p "$(dirname "$IMAGE")"
rm -f "$OUT/stage/images/LiveOS/rootfs.img"
rm -f "$IMAGE"
[[ -z $LIVE_STAGE ]] || tma_progress_update "$LIVE_STAGE" live-clean 1 1 tasks counter
tool_libs="$SQUASHFS_ROOT/usr/lib64:$SQUASHFS_ROOT/lib64:$SQUASHFS_ROOT/usr/lib:$SQUASHFS_ROOT/lib"
jobs=${TT_SQUASHFS_CPUS:-4}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || {
    printf 'build-live-root: TT_SQUASHFS_CPUS must be a positive integer.\n' >&2
    exit 1
}
LD_LIBRARY_PATH="$tool_libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# Count the tree up front so the -info entry lines can stream live compression
# progress instead of the phase jumping 0 -> 100% when the final bracket row
# appears (same mechanism as build-usb.sh's usb-compress phase).
live_root_items=$(find "$ROOTFS" -mindepth 0 -printf . | wc -c)
[[ $live_root_items =~ ^[1-9][0-9]*$ ]] || {
    printf 'build-live-root: could not count SquashFS input entries (%s).\n' "$live_root_items" >&2
    exit 1
}
LD_LIBRARY_PATH="$tool_libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    TMOS_CLI_PROGRESS_TOTAL="$live_root_items" \
    tma_tool_progress live-compress 'Compress live root image' squashfs-info files \
    "$SQUASHFS_BIN" "$ROOTFS" "$IMAGE" -noappend -all-root -comp zstd \
    -Xcompression-level 15 -b 1M -processors "$jobs" -info -progress
printf 'Built compressed live root (%s) at %s\n' "$(du -h "$IMAGE" | awk '{print $1}')" "$IMAGE"
