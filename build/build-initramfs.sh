#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD BUILD INITRAMFS' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD INITRAMFS'
tma_plan_singleton "action-${BASHPID}-build-initramfs" 'TMOS BUILD BUILD INITRAMFS'
INITRD_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $INITRD_STAGE ]]; then
    tma_progress_phase "$INITRD_STAGE" initrd-preflight 'Check host and installer inputs' 1
    tma_progress_phase "$INITRD_STAGE" initrd-plymouth 'Prepare installer splash assets' 1
    tma_progress_phase "$INITRD_STAGE" initrd-firmware 'Stage required hardware firmware' 1
    tma_progress_phase "$INITRD_STAGE" initrd-compile 'Build installer executable' 1
    tma_progress_phase "$INITRD_STAGE" initrd-dracut 'Generate installer initramfs' 1
    tma_progress_phase "$INITRD_STAGE" initrd-verify 'Verify initramfs contents' 1
fi
initrd_mark() {
    [[ -z $INITRD_STAGE ]] || tma_progress_update "$INITRD_STAGE" "$1" 1 1 tasks counter
}

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
OUT="$TMOS_TMOS_OUTPUT_ROOT/iso"
BIN="$TMOS_TOOLS_ROOT/installer/tt-installer"
OVERLAY="$ROOT/runtime/config/initrd-overlay"
BUILD_OVERLAY="$OVERLAY"
PLYMOUTH_THEME="$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos-installer"
PLYMOUTH_BGRT_THEME="$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos-installer-bgrt"
PLYMOUTH_BUILD="$TMOS_WORK_ROOT/TMOS/tmp/plymouth-installer"
FIRMWARE_STAGE="$TMOS_WORK_ROOT/TMOS/tmp/initramfs-firmware"
LIVE_RPM_ROOT="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload/live-rpms"
RPM_ROOT="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload/rpms"

if [[ $(rpm -E '%{fedora}') != ${TMOS_FEDORA_RELEASE:-44} || $(rpm -E '%{_arch}') != x86_64 ]]; then
    printf 'build-initramfs: build on Fedora %s x86_64.\n' "${TMOS_FEDORA_RELEASE:-44}" >&2
    exit 1
fi
for tool in dracut make rpm mount umount sleep mkdir losetup udevadm chvt realpath rm lsinitrd cpio zstd; do
    command -v "$tool" >/dev/null || { printf 'build-initramfs: missing %s\n' "$tool" >&2; exit 1; }
done

kernel_rpms=()
for package_name in kernel-core kernel-modules-core kernel-modules; do
    package_rpm=$(find "$RPM_ROOT" -maxdepth 1 -type f -name "$package_name-*.rpm" -print -quit)
    [[ -n $package_rpm ]] || {
        printf 'build-initramfs: full target RPM snapshot is missing the %s RPM.\n' "$package_name" >&2
        exit 1
    }
    kernel_rpms+=("$package_rpm")
done
# The Fedora Cloud build VM starts with kernel-modules-core only. Install the
# exact, signature-verified target kernel RPMs before using dracut so physical
# AMD/Intel drivers are available and the live root shares the same kernel.
sudo dnf install -y "${kernel_rpms[@]}"
kernel_version=$(rpm -q --qf '%{VERSION}-%{RELEASE}.%{ARCH}\n' kernel-core | sort -V | tail -n 1)
[[ -n "$kernel_version" ]] || { printf 'build-initramfs: no installed kernel-core package.\n' >&2; exit 1; }
[[ -d "/usr/lib/modules/$kernel_version" ]] || {
    printf 'build-initramfs: modules missing for kernel %s.\n' "$kernel_version" >&2
    exit 1
}
[[ -r "$OVERLAY/etc/systemd/system/tt-live-root.service" && \
   -x "$OVERLAY/usr/libexec/tt-prepare-sysroot" && \
   -L "$OVERLAY/etc/systemd/system/initrd-root-fs.target.wants/tt-live-root.service" && \
   -x "$OVERLAY/usr/libexec/tt-mount-media" && \
   -x "$OVERLAY/usr/libexec/tt-wait-display" && \
   -r "$OVERLAY/usr/libexec/tt-install-dnf-progress.sh" && \
   -r "$OVERLAY/etc/systemd/system/tt-media-mount.service" && \
   -L "$OVERLAY/etc/systemd/system/initrd.target.wants/tt-media-mount.service" ]] || {
    printf 'build-initramfs: initrd service overlay is incomplete.\n' >&2
    exit 1
}
initrd_mark initrd-preflight

mkdir -p "$OUT" "$TMOS_WORK_ROOT/TMOS/tmp"
node "$ROOT/build/generate-installer-splash.cjs"
[[ -s "$PLYMOUTH_THEME/tmos-installer.plymouth" && -s "$PLYMOUTH_THEME/tmos-installer.script" ]] || {
    printf 'build-initramfs: installer Plymouth theme is incomplete.\n' >&2
    exit 1
}
# The live USB boots with the firmware-background (BGRT) installer theme so the
# OEM logo stays on screen while the TMOS watermark is drawn over it. The
# script theme remains on the live root for plymouth-set-default-theme and for
# systems without BGRT after switch-root.
[[ -s "$PLYMOUTH_BGRT_THEME/tmos-installer-bgrt.plymouth" && \
   -s "$PLYMOUTH_BGRT_THEME/watermark.png" ]] || {
    printf 'build-initramfs: installer BGRT Plymouth theme is incomplete.\n' >&2
    exit 1
}
script_rpm=$(find "$LIVE_RPM_ROOT" -maxdepth 1 -type f -name 'plymouth-plugin-script-*.rpm' -print -quit)
[[ -n "$script_rpm" ]] || {
    printf 'build-initramfs: resolve installer-runtime packages before building the Plymouth initramfs.\n' >&2
    exit 1
}
plymouth_rpms=("$LIVE_RPM_ROOT"/plymouth-*.rpm)
[[ -f ${plymouth_rpms[0]} ]] || {
    printf 'build-initramfs: verified Plymouth runtime RPMs are missing from the target payload.\n' >&2
    exit 1
}
# dracut discovers its Plymouth module from the matching Fedora host runtime.
# Install the already-resolved target RPMs in the disposable build guest so
# the module and its tools are available during initramfs generation.
sudo dnf install -y "${plymouth_rpms[@]}"
# The two-step theme arrives with the target RPMs above; check the installed
# copy, not the pristine build-guest image. Two-step's optional title/message
# labels are not used by this theme (the splash is a watermark image), so the
# label renderers stay out of the initramfs: they would pull pango/cairo and
# still render nothing.
[[ -s /usr/lib64/plymouth/two-step.so ]] || {
    printf 'build-initramfs: Plymouth two-step plugin is missing from the build host (install plymouth-plugin-two-step).\n' >&2
    exit 1
}
rm -rf "$PLYMOUTH_BUILD"
mkdir -p "$PLYMOUTH_BUILD/rpm"
rpm2cpio "$script_rpm" | (cd "$PLYMOUTH_BUILD/rpm" && cpio -idm --quiet --no-absolute-filenames)
script_plugin=$(find "$PLYMOUTH_BUILD/rpm" -path '*/plymouth/script.so' -print -quit)
[[ -s "$script_plugin" ]] || {
    printf 'build-initramfs: script plugin RPM did not contain script.so.\n' >&2
    exit 1
}
# The stock Fedora script plugin crashes plymouthd before any splash is shown
# when the console message viewer is disabled (see the shipped patch). Use the
# NULL-guarded plugin built by build-plymouth-script-plugin.sh for the
# installer initramfs. Refuse to ship the crashing stock plugin instead of
# silently falling back to it.
patched_plugin="$TMOS_WORK_ROOT/TMOS/plymouth-patched/script.so"
if [[ -s $patched_plugin && -s $patched_plugin.sha256 ]] && \
   (cd "$(dirname "$patched_plugin")" && sha256sum --check --status script.so.sha256); then
    script_plugin="$patched_plugin"
    printf 'build-initramfs: using the patched Plymouth script plugin for the installer initramfs.\n'
else
    printf 'build-initramfs: patched Plymouth script plugin artifact is missing or unverified; run Build Plymouth script plugin first.\n' >&2
    exit 1
fi
patched_plugin_hash=$(awk '{print $1}' "$patched_plugin.sha256")
initrd_mark initrd-plymouth

# Source firmware from the selected Fedora RPM set. The build host may have a
# different Fedora release or a different set of installed GPU firmware.
rm -rf "$FIRMWARE_STAGE"
mkdir -p "$FIRMWARE_STAGE"
firmware_rpm_stage=$(mktemp -d "$TMOS_WORK_ROOT/TMOS/tmp/firmware-rpms.XXXXXX")
cleanup_firmware_rpms() { rm -rf -- "$firmware_rpm_stage"; }
trap cleanup_firmware_rpms EXIT
firmware_rpm_count=0
for package in "$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload/live-rpms"/*.rpm; do
    [[ -f $package ]] || continue
    package_name=$(rpm -qp --queryformat '%{NAME}' "$package")
    case $package_name in
        amd-gpu-firmware|intel-gpu-firmware|linux-firmware)
            rpm2cpio "$package" | (cd "$firmware_rpm_stage" && cpio -idm --quiet --no-absolute-filenames)
            firmware_rpm_count=$((firmware_rpm_count + 1))
            ;;
    esac
done
((firmware_rpm_count > 0)) || { printf 'build-initramfs: Fedora firmware RPMs are missing from the resolved payload.\n' >&2; exit 1; }
# The TTY-only offline live initramfs stages no firmware at all: no GPU, no
# audio, and no network firmware/drivers are needed before switch-root.
bash "$ROOT/build/prune-firmware.sh" "$FIRMWARE_STAGE" off none off all off off
cleanup_firmware_rpms
trap - EXIT
initrd_mark initrd-firmware

make -C "$ROOT/installer" clean BUILD_DIR="$TMOS_TOOLS_ROOT/installer"
make -C "$ROOT/installer" BUILD_DIR="$TMOS_TOOLS_ROOT/installer"
initrd_mark initrd-compile
if [[ ${TT_SERIAL_CONSOLE:-0} == 1 ]]; then
    BUILD_OVERLAY="$OUT/serial-overlay"
    rm -rf "$BUILD_OVERLAY"
    cp -a "$OVERLAY" "$BUILD_OVERLAY"
    find "$BUILD_OVERLAY/etc/systemd/system" -type f -exec \
        sed -i 's#TTYPath=/dev/tty1#TTYPath=/dev/ttyS0#' {} +
fi
utility_paths=()
for tool in mount umount sleep mkdir losetup udevadm chvt realpath rm; do
    utility_paths+=("$(command -v "$tool")")
done
# The kernel comes from the selected Fedora build guest, while the installer
# image must boot on physical AMD/Intel systems as well as QEMU. Use sloppy
# host collection and explicitly force the storage, network, display, and
# virtual-machine drivers required by supported installation targets.
# The 45plymouth dracut module installs the script plugin into the initramfs
# by copying /usr/lib64/plymouth/script.so straight from this build host
# (plymouth-populate-initrd), and dracut's inst() silently short-circuits on
# files already present - so an --include of the patched plugin after module
# install is a no-op. Overwrite the host copy with the verified patched binary
# before dracut so the module itself stages it; --include stays as a fallback
# for hosts that never installed the module's plugin.
HOST_SCRIPT_PLUGIN=/usr/lib64/plymouth/script.so
sudo install -m 0755 -o root -g root "$script_plugin" "$HOST_SCRIPT_PLUGIN"
host_plugin_hash=$(sudo sha256sum "$HOST_SCRIPT_PLUGIN" | awk '{print $1}')
[[ -n $host_plugin_hash && $host_plugin_hash == "$patched_plugin_hash" ]] || {
    printf 'build-initramfs: overwriting the host Plymouth script plugin with the patched binary failed (checksum mismatch).\n' >&2
    exit 1
}
printf 'build-initramfs: installed the patched Plymouth script plugin as %s for initramfs generation.\n' "$HOST_SCRIPT_PLUGIN"
initramfs="$OUT/initramfs-${kernel_version}.img"
dracut_modules=$(find /usr/lib/dracut/modules.d -mindepth 1 -maxdepth 1 -type d 2>/dev/null | wc -l)
[[ $dracut_modules =~ ^[1-9][0-9]*$ ]] || dracut_modules=1
TMOS_CLI_PROGRESS_TOTAL="$dracut_modules" \
tma_tool_progress initrd-dracut 'Generate installer initramfs' dracut items \
sudo dracut --verbose --force --hostonly --hostonly-mode sloppy --no-hostonly-cmdline --compress "zstd -19" \
    --kver "$kernel_version" \
    --tmpdir "$TMOS_WORK_ROOT/TMOS/tmp" \
    --add plymouth \
    --omit "network network-legacy iscsi nfs nbd fcoe cifs lunmask mdraid dmraid lvm multipath crypt crypt-gpg crypt-loop resume debug fips fips-crypto-policies openssl nss-softokn tpm2-tss systemd-pcrextend btrfs i18n memstrack systemd-battery-check prefixdevname virtfs virtiofs kernel-modules-extra" \
    --omit-drivers "zram snd snd_hda_intel snd_usb_audio r8169 e1000 e1000e virtio_net amdgpu i915 nouveau radeon virtio_gpu vmwgfx qxl vboxvideo bochs cirrus cirrus_qemu hyperv vkms xe ast mgag200 gma500 udl gud vgem" \
    --force-drivers "simpledrm virtio_pci virtio_blk virtio_scsi ahci nvme sd_mod sr_mod isofs loop overlay ext4 squashfs fat vfat efivarfs xhci_pci xhci_hcd usb_storage uas" \
    --include "$BUILD_OVERLAY" / \
    --include "$FIRMWARE_STAGE" /usr/lib/firmware \
    --include "$TMOS_WORK_ROOT/TMOS/branding-root/usr/share/tmos/branding" / \
    --include "$ROOT/runtime/config/no-swap" / \
    --include "$PLYMOUTH_THEME" /usr/share/plymouth/themes/tmos-installer \
    --include "$PLYMOUTH_BGRT_THEME" /usr/share/plymouth/themes/tmos-installer-bgrt \
    --include "$script_plugin" /usr/lib64/plymouth/script.so \
    --include /usr/lib64/plymouth/two-step.so /usr/lib64/plymouth/two-step.so \
    --install "$(IFS=' '; printf '%s' "${utility_paths[*]}")" \
    "$initramfs" "$kernel_version"
# dracut writes as root. The following verifier/pruner runs as the build user
# and replaces this file atomically, so make its input readable first.
sudo chmod 0644 "$initramfs"
initrd_mark initrd-dracut
bash "$ROOT/build/prune-initramfs-firmware.sh" "$initramfs"
initrd_mods=$(lsinitrd --mod "$initramfs")
for req_mod in systemd-initrd dracut-systemd plymouth; do
    grep -Fxq "$req_mod" <<<"$initrd_mods" || {
        printf 'build-initramfs: generated initramfs is missing required dracut module: %s\n' "$req_mod" >&2
        exit 1
    }
done
# Fail early at the generating stage if the installer initramfs still ships a
# script plugin other than the patched binary. verify-usb re-checks this at
# step 18, but surfacing it here catches a regression at the step that builds
# the initramfs instead of 3 steps later. A missing/mismatched plugin must fail
# loudly: unlike piped pipelines under `set -e`, this records exactly why.
initrd_plugin_tmp="${TMOS_WORK_ROOT:-$OUT}/initrd-script.so.probe"
rm -f "$initrd_plugin_tmp"
set +e
initrd_lsinitrd_err=$(lsinitrd --file usr/lib64/plymouth/script.so "$initramfs" 2>&1 >"$initrd_plugin_tmp")
initrd_lsinitrd_rc=$?
set -e
initrd_plugin_size=0; initrd_plugin_hash=''
if [[ -s $initrd_plugin_tmp ]]; then
    initrd_plugin_size=$(stat -c %s "$initrd_plugin_tmp")
    initrd_plugin_hash=$(sha256sum "$initrd_plugin_tmp" | awk '{print $1}')
fi
rm -f "$initrd_plugin_tmp"
if [[ $initrd_plugin_size -eq 0 || -z $initrd_plugin_hash || $initrd_plugin_hash != "$patched_plugin_hash" ]]; then
    {
        printf 'build-initramfs: installer initramfs does not carry the staged patched script plugin.\n'
        printf '  expected sha256: %s\n' "$patched_plugin_hash"
        if [[ -n $initrd_plugin_hash ]]; then
            printf '  found sha256:    %s (%s bytes)\n' "$initrd_plugin_hash" "$initrd_plugin_size"
        else
            printf '  found:           none (lsinitrd --file rc=%s)\n' "$initrd_lsinitrd_rc"
            [[ -z $initrd_lsinitrd_err ]] || printf '  lsinitrd stderr: %s\n' "$initrd_lsinitrd_err"
        fi
        printf '  plymouth entries in archive:\n'
        lsinitrd "$initramfs" 2>/dev/null | grep -E 'usr/lib(64)?/plymouth/' | sed 's/^/    /'
        printf '  staged patched plugin: %s (%s bytes)\n' "$script_plugin" "$(stat -c %s "$script_plugin" 2>/dev/null || echo '?')"
        printf '  hint: a missing plugin usually means dracut-install aborted on the\n'
        printf '        artifact (buffer-overflow on its DT_RUNPATH) and the --include was\n'
        printf '        silently skipped; rebuild via Build Plymouth script plugin, which\n'
        printf '        strips the binary and removes the runpath before staging it.\n'
    } >&2
    exit 1
fi
printf 'build-initramfs: installer initramfs carries the patched Plymouth script plugin (sha256 %s, %s bytes).\n' "${initrd_plugin_hash:0:12}" "$initrd_plugin_size"
initrd_tree=$(lsinitrd "$initramfs")
# The live installer is text/TTY only. It must not carry GPU firmware or GPU
# drivers: simpledrm/efifb provides the console, and the target's firmware is
# installed from the offline RPM payload during installation.
if grep -Eq 'usr/lib/firmware/(amdgpu|i915|xe)/' <<<"$initrd_tree"; then
    printf 'build-initramfs: live initramfs must not contain GPU firmware.\n' >&2
    exit 1
fi
if grep -Eq 'usr/lib/modules/[^[:space:]]+/kernel/drivers/gpu/drm/(amd/amdgpu|i915)/' <<<"$initrd_tree"; then
    printf 'build-initramfs: live initramfs must not contain amdgpu/i915 drivers.\n' >&2
    exit 1
fi
if grep -Eq 'usr/lib/modules/[^[:space:]]+/kernel/(sound|drivers/soundwire)/' <<<"$initrd_tree"; then
    printf 'build-initramfs: live initramfs must not contain audio drivers.\n' >&2
    exit 1
fi
if grep -Eq 'usr/lib/modules/[^[:space:]]+/kernel/drivers/net/' <<<"$initrd_tree" || \
   grep -Eq 'usr/lib/firmware/(rtl_nic|sof|sof-tplg)/' <<<"$initrd_tree"; then
    printf 'build-initramfs: live initramfs must not contain network/audio firmware or drivers.\n' >&2
    exit 1
fi
while IFS= read -r firmware_entry; do
    case $firmware_entry in
        *usr/lib/firmware/*) firmware_rel=${firmware_entry#*usr/lib/firmware/} ;;
        *lib/firmware/*) firmware_rel=${firmware_entry#*lib/firmware/} ;;
        *) continue ;;
    esac
    firmware_rel=${firmware_rel%/}
    case $firmware_rel in
        intel|intel/*) ;;
        *) printf 'build-initramfs: unexpected firmware in initramfs: %s\n' "$firmware_rel" >&2; exit 1 ;;
    esac
done < <(grep -E '(^|/)(usr/)?lib/firmware/' <<<"$initrd_tree")
if grep -Eq 'usr/lib/modules/[^[:space:]]+/kernel/(drivers/net/wireless|drivers/staging/rtl8723bs|net/wireless|net/mac80211)/' <<<"$initrd_tree"; then
    printf 'build-initramfs: Wi-Fi kernel modules are present in the initramfs.\n' >&2
    exit 1
fi
cp "/boot/vmlinuz-${kernel_version}" "$OUT/vmlinuz-${kernel_version}"
initrd_mark initrd-verify
printf 'Built kernel and installer initramfs in %s\n' "$OUT"
