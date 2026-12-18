#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD VERIFY USB' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD VERIFY USB'
tma_plan_singleton "action-${BASHPID}-verify-usb" 'TMOS BUILD VERIFY USB'
VERIFY_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $VERIFY_STAGE ]]; then
    tma_progress_phase "$VERIFY_STAGE" verify-image 'Validate image and GPT layout' 3
    tma_progress_phase "$VERIFY_STAGE" verify-boot 'Inspect signed UEFI boot files' 18
    tma_progress_phase "$VERIFY_STAGE" verify-initrd 'Verify initramfs drivers and firmware' 8
    # The manifest contributes its exact path count to this progress phase.
    tma_progress_phase "$VERIFY_STAGE" verify-media 'Inspect installer media inventory' 50
    tma_progress_phase "$VERIFY_STAGE" verify-packages 'Verify RPM payloads and checksums' 75
    tma_progress_phase "$VERIFY_STAGE" verify-installer 'Verify installer workflow and TD desktop' 30
    # 24 app checks cover the version manifest, all nine app archives,
    # TMT/TMS bundle contents, and TMSSH's five required archive members.
    tma_progress_phase "$VERIFY_STAGE" verify-apps 'Verify bundled application files' 24
    # 32 checks include hardware, Plymouth, and installer validation.
    tma_progress_phase "$VERIFY_STAGE" verify-live 'Verify live-root hardware contents' 32
    tma_progress_phase "$VERIFY_STAGE" verify-checksum 'Verify final USB checksum' 3
fi
declare -A VERIFY_PROGRESS_DONE=()
declare -A VERIFY_PROGRESS_TOTAL=()
VERIFY_PROGRESS_DONE[image]=0; VERIFY_PROGRESS_TOTAL[image]=3
VERIFY_PROGRESS_DONE[boot]=0; VERIFY_PROGRESS_TOTAL[boot]=18
VERIFY_PROGRESS_DONE[initrd]=0; VERIFY_PROGRESS_TOTAL[initrd]=8
VERIFY_PROGRESS_DONE[media]=0; VERIFY_PROGRESS_TOTAL[media]=51
# 26 call sites + one 2-check advance + two extra media-tool loop passes.
VERIFY_PROGRESS_DONE[packages]=0; VERIFY_PROGRESS_TOTAL[packages]=29
VERIFY_PROGRESS_DONE[installer]=0; VERIFY_PROGRESS_TOTAL[installer]=28
VERIFY_PROGRESS_DONE[apps]=0; VERIFY_PROGRESS_TOTAL[apps]=22
VERIFY_PROGRESS_DONE[live]=0; VERIFY_PROGRESS_TOTAL[live]=34
VERIFY_PROGRESS_DONE[checksum]=0; VERIFY_PROGRESS_TOTAL[checksum]=3
verify_advance() {
    local id=$1 amount=${2:-1} total current next
    [[ -z $VERIFY_STAGE ]] && return 0
    total=${VERIFY_PROGRESS_TOTAL[$id]:-0}
    current=${VERIFY_PROGRESS_DONE[$id]:-0}
    [[ $total -gt 0 && $amount -gt 0 ]] || { printf 'verify-usb: invalid progress unit for %s\n' "$id" >&2; return 2; }
    next=$((current + amount))
    ((next <= total)) || { printf 'verify-usb: progress overflow for %s (%s/%s + %s)\n' "$id" "$current" "$total" "$amount" >&2; return 2; }
    VERIFY_PROGRESS_DONE[$id]=$next
    tma_progress_update "$VERIFY_STAGE" "verify-$id" "$next" "$total" checks counter
}
verify_mark() {
    local id=$1 total current
    [[ -z $VERIFY_STAGE ]] && return 0
    total=${VERIFY_PROGRESS_TOTAL[$id]:-0}
    current=${VERIFY_PROGRESS_DONE[$id]:-0}
    if ((current != total)); then
        printf 'verify-usb: progress accounting mismatch for %s (%s/%s checks)\n' "$id" "$current" "$total" >&2
        return 2
    fi
}
verify_relative_checksum_name() {
    local checksum_file=$1 expected_name=$2 actual_name
    actual_name=$(awk 'NR == 1 { print $2; exit }' "$checksum_file")
    actual_name=${actual_name#\*}
    if [[ $actual_name != "$expected_name" ]]; then
        printf 'verify-usb: %s must reference the relative filename %s (found %s).\n' \
            "$(basename -- "$checksum_file")" "$expected_name" "${actual_name:-<empty>}" >&2
        return 1
    fi
}
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/config/release.conf"
IMAGE=${1:-${USB_IMAGE_OUTPUT:-$TMOS_TMOS_OUTPUT_ROOT/usb/tmos-$DISTRO_VERSION-x86_64.img}}
for tool in cpio mcopy node rpm rpm2cpio sha256sum grep lsinitrd tar; do
    command -v "$tool" >/dev/null || { printf 'verify-usb: missing %s\n' "$tool" >&2; exit 1; }
done
[[ -s $IMAGE && -s $IMAGE.sha256 ]] || { echo 'verify-usb: USB image or checksum is missing.' >&2; exit 1; }
verify_advance image
offset=$(node "$ROOT/build/usb-image.cjs" offset "$IMAGE")
verify_advance image
node "$ROOT/build/usb-image.cjs" check "$IMAGE"
verify_advance image
TOOLS="$TMOS_TOOLS_ROOT/squashfs-tools/root"
UNSQUASHFS=$(command -v unsquashfs || true)
SQFSCAT=$(command -v sqfscat || true)
UNSQUASHFS=${UNSQUASHFS:-$TOOLS/usr/bin/unsquashfs}
SQFSCAT=${SQFSCAT:-$TOOLS/usr/bin/sqfscat}
[[ -x $UNSQUASHFS && -x $SQFSCAT ]] || { echo 'verify-usb: SquashFS tools are missing.' >&2; exit 1; }
run_squashfs_tool() {
    # These tools may need private libraries from the downloaded SquashFS
    # tool bundle. Keep that loader path local: exporting it breaks later
    # system tools such as Node by making them load incompatible libm/libc.
    env LD_LIBRARY_PATH="$TOOLS/usr/lib64:$TOOLS/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$@"
}
VERIFY_TMP_ROOT="${TMOS_VERIFY_TMP_ROOT:-$TMOS_WORK_ROOT/TMOS/tmp}"
mkdir -p "$VERIFY_TMP_ROOT"
work=$(mktemp -d "$VERIFY_TMP_ROOT/verify-usb.XXXXXX")
trap 'rm -rf -- "$work"' EXIT

assert_firmware_allowlist() {
    local listing=$1 image_name=$2 line firmware_rel
    while IFS= read -r line; do
        case $line in
            *usr/lib/firmware/*) firmware_rel=${line#*usr/lib/firmware/} ;;
            *lib/firmware/*) firmware_rel=${line#*lib/firmware/} ;;
            *) continue ;;
        esac
        firmware_rel=${firmware_rel%/}
        case $firmware_rel in
            amdgpu|amdgpu/*|i915|i915/*|xe|xe/*|intel|intel/*|rtl_nic|rtl_nic/*|e1000e|e1000e/*|bnx2|bnx2/*|bnx2x|bnx2x/*|bnx2fc|bnx2fc/*|qed|qed/*|qed2|qed2/*|cxgb4|cxgb4/*|liquidio|liquidio/*|mrvl|mrvl/*|mlxsw|mlxsw/*|mellanox|mellanox/*|cavium|cavium/*|nfp|nfp/*|qlogic|qlogic/*|qla2xxx|qla2xxx/*|tg3|tg3/*|bna|bna/*|myri10ge|myri10ge/*|qlcnic|qlcnic/*|enic|enic/*|hfi1|hfi1/*|ice|ice/*|i40e|i40e/*|iavf|iavf/*|ixgbe|ixgbe/*|igb|igb/*|igc|igc/*|e1000|e1000/*|atlantic|atlantic/*|aquantia|aquantia/*|realtek|realtek/*|r8169|r8169/*|r8125|r8125/*) ;;
            *) printf 'verify-usb: unexpected firmware in %s: %s\n' "$image_name" "$firmware_rel" >&2; exit 1 ;;
        esac
    done < <(grep -E '(^|/)(usr/)?lib/firmware/' <<<"$listing")
}
verify_mark image

for required in EFI/BOOT/BOOTX64.EFI EFI/BOOT/grubx64.efi EFI/BOOT/mmx64.efi \
    EFI/fedora/grub.cfg EFI/BOOT/grub.cfg boot/grub/grub.cfg images/vmlinuz images/initramfs.img; do
    mkdir -p "$work/$(dirname "$required")"
    mcopy -i "$IMAGE@@$offset" "::/$required" "$work/$required"
    verify_advance boot
done
grub_config="$work/boot/grub/grub.cfg"
cmp -s "$grub_config" "$work/EFI/fedora/grub.cfg" && \
cmp -s "$grub_config" "$work/EFI/BOOT/grub.cfg" && \
grep -Fq 'search --no-floppy --file --set=root /images/vmlinuz' "$grub_config" || {
    echo 'verify-usb: signed EFI loaders must contain the standalone menu and locate the kernel by file.' >&2; exit 1;
}
verify_advance boot
grep -Fq 'set timeout=0' "$grub_config" && grep -Fq 'set timeout_style=hidden' "$grub_config" || {
    echo 'verify-usb: GRUB must hide its menu and boot the default entry immediately.' >&2; exit 1;
}
verify_advance boot
grep -Fq 'rhgb quiet rd.quiet loglevel=0 rd.udev.log_level=3 rd.systemd.show_status=0 systemd.show_status=0' "$grub_config" || {
    echo 'verify-usb: USB boot is missing quiet Plymouth-first kernel options.' >&2; exit 1;
}
if grep -Fq 'i915.fastboot=' "$grub_config"; then
    echo 'verify-usb: the boot config must not override the i915 fastboot default.' >&2; exit 1;
fi
verify_advance boot
grep -Fq 'rd.neednet=0 rd.plymouth=1 plymouth.enable=1' "$grub_config" || {
    echo 'verify-usb: USB boot is missing live installer Plymouth options.' >&2; exit 1;
}
verify_advance boot
grep -Fq 'rd.driver.blacklist=nouveau,nvidia,nvidia_drm,nvidia_modeset,nvidia_uvm modprobe.blacklist=nouveau,nvidia,nvidia_drm,nvidia_modeset,nvidia_uvm' "$grub_config" || {
    echo 'verify-usb: USB boot must block unsupported NVIDIA drivers while retaining AMD and Intel.' >&2; exit 1;
}
verify_advance boot
if grep -Eq '^[[:space:]]*echo[[:space:]]' "$grub_config"; then
    echo 'verify-usb: GRUB still prints text before the Plymouth splash.' >&2; exit 1;
fi
verify_advance boot
initrd_tree=$(lsinitrd "$work/images/initramfs.img")
initrd_mods=$(lsinitrd --mod "$work/images/initramfs.img")
for req_mod in systemd-initrd dracut-systemd plymouth; do
    grep -Fxq "$req_mod" <<<"$initrd_mods" || {
        echo "verify-usb: installer initramfs is missing required dracut module: $req_mod" >&2; exit 1;
    }
done
# The live installer is TTY-only. simpledrm/efifb provides the console, so the
# GRUB-loaded initramfs must not carry GPU firmware or amdgpu/i915 drivers.
if grep -Eq 'usr/lib/firmware/(amdgpu|i915|xe)/' <<<"$initrd_tree"; then
    echo 'verify-usb: GPU firmware is present in the TTY-only live initramfs.' >&2; exit 1;
fi
verify_advance initrd
if grep -Eq 'usr/lib/modules/[^[:space:]]+/kernel/drivers/gpu/drm/(amd/amdgpu|i915)/' <<<"$initrd_tree"; then
    echo 'verify-usb: amdgpu/i915 driver is present in the TTY-only live initramfs.' >&2; exit 1;
fi
if grep -Eq 'usr/lib/modules/[^[:space:]]+/kernel/(sound|drivers/soundwire)/' <<<"$initrd_tree"; then
    echo 'verify-usb: audio drivers are present in the TTY-only live initramfs.' >&2; exit 1;
fi
verify_advance initrd
if grep -Eq 'usr/lib/modules/[^[:space:]]*/kernel/drivers/gpu/drm/nouveau/' <<<"$initrd_tree" || \
    grep -Eq 'usr/lib/firmware/nvidia/' <<<"$initrd_tree"; then
    echo 'verify-usb: unsupported NVIDIA/Nouveau driver or firmware is present in initramfs.' >&2; exit 1;
fi
verify_advance initrd
if grep -Eq 'usr/lib/modules/[^[:space:]]+/kernel/drivers/net/' <<<"$initrd_tree" || \
   grep -Eq 'usr/lib/firmware/(rtl_nic|sof|sof-tplg)/' <<<"$initrd_tree"; then
    echo 'verify-usb: network/audio firmware or drivers are present in the TTY-only live initramfs.' >&2; exit 1;
fi
verify_advance initrd
verify_advance initrd
verify_advance initrd
if grep -Eq 'usr/lib/modules/[^[:space:]]+/kernel/(drivers/net/wireless|drivers/staging/rtl8723bs|net/wireless|net/mac80211)/' <<<"$initrd_tree"; then
    echo 'verify-usb: Wi-Fi kernel modules are present in the initramfs.' >&2; exit 1;
fi
verify_advance initrd
assert_firmware_allowlist "$initrd_tree" 'installer initramfs'
verify_advance initrd
verify_mark initrd
for pe_file in EFI/BOOT/BOOTX64.EFI EFI/BOOT/grubx64.efi EFI/BOOT/mmx64.efi images/vmlinuz; do
    node "$ROOT/build/check-pe-signatures.cjs" "$work/$pe_file"
    verify_advance boot
done
verify_mark boot
mcopy -i "$IMAGE@@$offset" ::/media.squashfs "$work/media.squashfs"
verify_advance media
tree=$(run_squashfs_tool "$UNSQUASHFS" -l -no-progress "$work/media.squashfs")
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/fedora-rpms/repodata/repomd.xml >"$work/fedora-repomd.xml"
grep -Eq '<data type="group(_gz|_zck)?"' "$work/fedora-repomd.xml" || {
    echo 'verify-usb: embedded Fedora repository has no GNOME comps group metadata.' >&2; exit 1;
}
media_required=(
    images/LiveOS/rootfs.squashfs \
    repo/fedora-direct.repo \
    repo/fedora-rpms/repodata/repomd.xml \
    repo/fedora-rpms/SHA256SUMS \
    repo/packages/repodata/repomd.xml \
    repo/package-snapshot.json \
    repo/install/desktop.sh \
    repo/install/desktop-profile.txt \
    repo/install/tmos-verify-desktop \
    repo/install/plymouth-script.so \
    repo/install/plymouth-script.so.sha256 \
    repo/install/td-payload.tar.gz \
    repo/install/td-payload.tar.gz.sha256 \
    repo/install/steam32-gl.tar.gz \
    repo/install/steam32-gl.tar.gz.sha256 \
    repo/install/steam-launcher.tar.gz \
    repo/install/steam-launcher.tar.gz.sha256 \
    repo/install/steam-xwayland.tar.gz \
    repo/install/steam-xwayland.tar.gz.sha256 \
    repo/desktop/usr/share/fonts/tmos/kanit/Kanit-Regular.ttf \
    repo/desktop/etc/fonts/conf.d/99-tmos-kanit.conf \
    repo/packages/tmos-amd-mesa.rpm \
    repo/packages/tmos-amd-mesa.rpm.sha256 \
    repo/packages/tmos-intel-mesa.rpm \
    repo/packages/tmos-intel-mesa.rpm.sha256 \
    repo/packages/tmos-vm-mesa.rpm \
    repo/packages/tmos-vm-mesa.rpm.sha256 \
    repo/packages/tmos-libva.rpm \
    repo/packages/tmos-libva.rpm.sha256 \
    repo/packages/tmos-intel-media.rpm \
    repo/packages/tmos-intel-media.rpm.sha256 \
    repo/packages/tmos-ffmpeg.rpm \
    repo/packages/tmos-ffmpeg.rpm.sha256 \

    repo/system-tools/scrcpy/scrcpy \
    repo/system-tools/scrcpy/adb \
    repo/system-tools/scrcpy/scrcpy-server \
    repo/plymouth/tmos/tmos.plymouth \
    repo/plymouth/tmos/tmos.script \
    repo/plymouth/tmos/watermark.png \
    repo/plymouth/tmos-server/tmos-server.plymouth \
    repo/plymouth/tmos-server/tmos-server.script \
    repo/plymouth/tmos-server/watermark.png \
    repo/install/prune-firmware.sh \
    repo/install/prune-wireless-modules.sh \
    repo/gpu-policy/amd/etc/modprobe.d/tmos-gpu-policy.conf \
    repo/gpu-policy/intel/etc/modprobe.d/tmos-gpu-policy.conf \
    repo/gpu-policy/vm/etc/modprobe.d/tmos-gpu-policy.conf \
    repo/gpu-policy/live/etc/modprobe.d/tmos-gpu-policy.conf \
    repo/wifi-policy/off/etc/modprobe.d/tmos-wifi-off.conf \
    repo/power-key/etc/systemd/logind.conf.d/90-tmos-power-key.conf \
    repo/desktop/usr/libexec/tmos-set-dnf-mirror \
    repo/desktop/usr/libexec/tmos-app-server-stopped \
    repo/desktop/etc/polkit-1/rules.d/61-tmos-dnf-mirror.rules \
    repo/desktop/etc/tmos/mirrors.json \
    repo/keys/RPM-GPG-KEY-fedora-${TMOS_FEDORA_RELEASE:-44}-primary \
    repo/keys/fedora-release \
    repo/packages/installed-system.txt \
    repo/packages/amd-profile.txt \
    repo/first-boot-test/SHA256SUMS \
    repo/first-boot-test/usr/libexec/tmos-first-boot-test \
    repo/first-boot-test/usr/libexec/tmos-remove-first-boot-test \
    repo/first-boot-test/usr/libexec/tmos-first-boot-check \
    repo/first-boot-test/usr/lib/systemd/system/tmos-first-boot-test.service \
    repo/first-boot-test/usr/lib/systemd/system/tmos-first-boot-check.service \
    repo/first-boot-test/usr/lib/systemd/system/tmos-first-boot-check.timer \
    repo/packages/tmos-logos.rpm \
    repo/packages/tmos-logos.rpm.sha256 \
    repo/packages/installer-runtime-rpm-manifest.sha256 \
    repo/apps/installed-apps.txt \
    repo/apps/app-versions.json \
    repo/server-apps/server-apps.json
)
# Two media probes run before the manifest list, then nine fixed checks follow
# it (selinux/plymouth, first-boot diagnostics, and the RPM snapshot).
VERIFY_PROGRESS_TOTAL[media]=$(( ${#media_required[@]} + 15 ))
for required in "${media_required[@]}"; do
    grep -Fqx "squashfs-root/$required" <<<"$tree" || {
        printf 'verify-usb: missing installer file: %s\n' "$required" >&2; exit 1;
    }
    verify_advance media
done
# The 32-bit GL inputs must never be installable from the offline snapshot;
# only the extracted /opt/tmos/steam32-gl bundle exposes them.
if grep -Eq 'squashfs-root/repo/fedora-rpms/(mesa-dri-drivers|mesa-libGL|mesa-libEGL|mesa-libgbm|libglvnd|libglvnd-glx|libglvnd-egl|llvm-libs)-[^/]+[.]i686[.]rpm$' <<<"$tree"; then
    echo 'verify-usb: 32-bit GL packages leaked into the offline snapshot.' >&2; exit 1
fi
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/install/steam32-gl.tar.gz >"$work/steam32-gl.tar.gz"
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/install/steam-launcher.tar.gz >"$work/steam-launcher.tar.gz"
steam_list=$(tar -tzf "$work/steam32-gl.tar.gz")
grep -qx 'steam32-gl/lib/dri/radeonsi_dri.so' <<<"$steam_list" || {
    echo 'verify-usb: the Steam 32-bit GL bundle is missing the radeonsi driver.' >&2; exit 1;
}
grep -qx 'steam32-gl/share/tmos/steam32-gl-manifest.json' <<<"$steam_list" || {
    echo 'verify-usb: the Steam 32-bit GL bundle is missing its manifest.' >&2; exit 1;
}
launcher_list=$(tar -tzf "$work/steam-launcher.tar.gz")
grep -qx 'steam-launcher/bin_steam.sh' <<<"$launcher_list" || {
    echo 'verify-usb: the Steam launcher archive is missing bin_steam.sh.' >&2; exit 1;
}
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/install/steam-xwayland.tar.gz >"$work/steam-xwayland.tar.gz"
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/install/td-payload.tar.gz >"$work/td-payload.tar.gz"
td_list=$(tar -tzf "$work/td-payload.tar.gz")
for td_required in ./opt/tmos/bin/td-compositor ./opt/tmos/bin/td-shell ./usr/lib/systemd/system/td-session.service ./usr/lib/systemd/system/td-compositor.service; do
    grep -qx "$td_required" <<<"$td_list" || {
        echo "verify-usb: the TD payload is missing $td_required." >&2; exit 1;
    }
done
xwayland_list=$(tar -tzf "$work/steam-xwayland.tar.gz")
grep -qx 'steam/bin/Xwayland' <<<"$xwayland_list" || {
    echo 'verify-usb: the bundled Xwayland binary is missing.' >&2; exit 1;
}
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/installed-system.txt >"$work/installed-system.txt"
# Xwayland must never be part of the installed system; the Steam bundle is the
# only copy.
grep -Fxq xorg-x11-server-Xwayland "$work/installed-system.txt" && {
    echo 'verify-usb: Xwayland must not be installed into the system.' >&2; exit 1;
}
# dnf5's offline "download --resolve" silently drops conditional rich
# dependencies it cannot satisfy. selinux-policy's "(rpm-plugin-selinux if
# rpm-libs)" was lost that way and the guest's base-system transaction failed,
# so require the plugin both in the manifest the guest reads and in the
# embedded snapshot itself.
grep -Fxq rpm-plugin-selinux "$work/installed-system.txt" || {
    printf 'verify-usb: installed-system package manifest is missing rpm-plugin-selinux.\n' >&2
    exit 1
}
grep -Eq '^squashfs-root/repo/fedora-rpms/rpm-plugin-selinux-[^/]+[.]x86_64[.]rpm$' <<<"$tree" || {
    printf 'verify-usb: rpm-plugin-selinux is absent from the embedded Fedora snapshot.\n' >&2
    exit 1
}
for package in plymouth-plugin-script; do
    grep -Fxq "$package" "$work/installed-system.txt" || {
        printf 'verify-usb: installed-system package manifest is missing %s for the static Plymouth theme.\n' "$package" >&2
        exit 1
    }
done
verify_advance media
# The media stages the patched Plymouth script plugin (NULL-guarded) beside
# the installer snippet; the installer initramfs must carry exactly that
# binary - the stock Fedora script.so crashes plymouthd before a splash shows.
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/install/plymouth-script.so >"$work/plymouth-script.so"
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/install/plymouth-script.so.sha256 >"$work/plymouth-script.so.sha256"
(cd "$work" && sha256sum --check --status plymouth-script.so.sha256) || {
    echo 'verify-usb: patched Plymouth script plugin failed its checksum check.' >&2; exit 1;
}
lsinitrd --file usr/lib64/plymouth/script.so "$work/images/initramfs.img" >"$work/initramfs-script.so"
cmp -s "$work/initramfs-script.so" "$work/plymouth-script.so" || {
    echo 'verify-usb: installer initramfs ships a script.so other than the staged patched plugin.' >&2; exit 1;
}
verify_advance media
first_boot_test_work="$work/first-boot-test"
mkdir -p "$first_boot_test_work/usr/libexec" "$first_boot_test_work/usr/lib/systemd/system"
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/first-boot-test/SHA256SUMS >"$first_boot_test_work/SHA256SUMS"
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/first-boot-test/usr/libexec/tmos-first-boot-test >"$first_boot_test_work/usr/libexec/tmos-first-boot-test"
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/first-boot-test/usr/libexec/tmos-remove-first-boot-test >"$first_boot_test_work/usr/libexec/tmos-remove-first-boot-test"
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/first-boot-test/usr/lib/systemd/system/tmos-first-boot-test.service >"$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-test.service"
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/first-boot-test/usr/libexec/tmos-first-boot-check >"$first_boot_test_work/usr/libexec/tmos-first-boot-check"
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/first-boot-test/usr/lib/systemd/system/tmos-first-boot-check.service >"$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-check.service"
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/first-boot-test/usr/lib/systemd/system/tmos-first-boot-check.timer >"$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-check.timer"
verify_advance media
(
    cd "$first_boot_test_work"
    sha256sum --check SHA256SUMS
) || { echo 'verify-usb: first-boot diagnostic files failed their checksum check.' >&2; exit 1; }
grep -Fq 'ExecStart=/usr/libexec/tmos-first-boot-test' \
    "$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-test.service" && \
grep -Fq 'ConditionPathExists=!/var/lib/tmos/first-boot-test/complete' \
    "$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-test.service" || {
    echo 'verify-usb: first-boot diagnostic unit is not one-shot.' >&2; exit 1;
}
grep -Fq 'ExecStart=/usr/libexec/tmos-first-boot-check' \
    "$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-check.service" && \
grep -Fq 'ConditionPathExists=!/var/lib/tmos/first-boot-check/complete' \
    "$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-check.service" && \
grep -Fq 'OnBootSec=45s' \
    "$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-check.timer" && \
grep -Fq 'Unit=tmos-first-boot-check.service' \
    "$first_boot_test_work/usr/lib/systemd/system/tmos-first-boot-check.timer" || {
    echo 'verify-usb: first-boot hardware check unit/timer is incomplete.' >&2; exit 1;
}
grep -Fq 'tms-kms-client' "$first_boot_test_work/usr/libexec/tmos-first-boot-check" && \
grep -Fq '"$TMS_CLIENT" --list' "$first_boot_test_work/usr/libexec/tmos-first-boot-check" && \
grep -Fq '"$TMS_CLIENT" --capture' "$first_boot_test_work/usr/libexec/tmos-first-boot-check" && \
grep -Fq 'VA-API H.264 encode' "$first_boot_test_work/usr/libexec/tmos-first-boot-check" && \
grep -Fq 'uname -n' "$first_boot_test_work/usr/libexec/tmos-first-boot-check" || {
    echo 'verify-usb: first-boot hardware check is missing KMS/VA-API probes.' >&2; exit 1;
}
verify_advance media
verify_advance media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/package-snapshot.json >"$work/package-snapshot.json"
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/fedora-rpms/SHA256SUMS >"$work/fedora-rpm-SHA256SUMS"
node - "$work/package-snapshot.json" "$work/fedora-rpm-SHA256SUMS" "${TMOS_FEDORA_RELEASE:-44}" <<'NODE'
const fs = require('node:fs');
const [manifestPath, sumsPath, targetFedora] = process.argv.slice(2);
const manifest = JSON.parse(fs.readFileSync(manifestPath, 'utf8'));
const sums = new Map(fs.readFileSync(sumsPath, 'utf8').trim().split('\n').map(line => {
  const match = line.match(/^([a-f0-9]{64})\s+\*?(.+)$/);
  if (!match) throw new Error(`Invalid RPM checksum row: ${line}`);
  return [match[2], match[1]];
}));
if (manifest.targetFedora !== Number(targetFedora) || manifest.architecture !== 'x86_64' ||
    !manifest.packages.length || new Set(manifest.packages.map(pkg => pkg.filename)).size !== manifest.packages.length) {
  throw new Error('Offline RPM manifest has the wrong target, architecture, or duplicate package names.');
}
for (const pkg of manifest.packages) {
  if (sums.get(pkg.filename) !== pkg.sha256 || pkg.fedoraSignatureRequired !== true)
    throw new Error(`RPM checksum/signature policy mismatch: ${pkg.filename}`);
}
if (sums.size !== manifest.packages.length)
  throw new Error('RPM checksum list and package manifest contain different package counts.');
NODE
verify_advance media
verify_mark media
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-amd-mesa.rpm >"$work/tmos-amd-mesa.rpm"
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-amd-mesa.rpm.sha256 >"$work/tmos-amd-mesa.rpm.sha256"
verify_advance packages
verify_relative_checksum_name "$work/tmos-amd-mesa.rpm.sha256" tmos-amd-mesa.rpm || exit 1
(cd "$work" && sha256sum --check tmos-amd-mesa.rpm.sha256) || {
    echo 'verify-usb: TMOS AMD Mesa RPM checksum does not match the staged package.' >&2; exit 1;
}
verify_advance packages
rpm -qp --provides "$work/tmos-amd-mesa.rpm" | grep -Fq 'libgbm.so.1()(64bit)' || {
    echo 'verify-usb: TMOS AMD Mesa RPM does not provide libgbm.so.1.' >&2; exit 1;
}
amd_mesa_requires=$(rpm -qp --requires "$work/tmos-amd-mesa.rpm")
if grep -q '^pkgconfig(' <<<"$amd_mesa_requires"; then
    echo 'verify-usb: TMOS AMD Mesa RPM requires build-only pkgconfig packages that are absent from the offline snapshot.' >&2; exit 1;
fi
verify_advance packages
# Capture the file list once: piping rpm directly into `grep -q` trips
# SIGPIPE (exit 141) under `set -o pipefail` whenever the match is early in
# the list, which made this check order-dependent.
mesa_amd_files=$(rpm -qlp "$work/tmos-amd-mesa.rpm")
grep -Fq '/usr/lib64/libGLX_mesa.so.0' <<<"$mesa_amd_files" || {
    echo 'verify-usb: TMOS AMD Mesa RPM is missing the GLX vendor library (OpenGL).' >&2; exit 1;
}
rpm -qp --provides "$work/tmos-amd-mesa.rpm" | grep -Eq '^mesa-libGL\(x86-64\) = [0-9]' || {
    echo 'verify-usb: TMOS AMD Mesa RPM is missing the mesa-libGL capability.' >&2; exit 1;
}
grep -Fq '/usr/lib64/dri/radeonsi_drv_video.so' <<<"$mesa_amd_files" || {
    echo 'verify-usb: TMOS AMD Mesa RPM is missing its VA-API driver.' >&2; exit 1;
}
for dri in swrast_dri.so kms_swrast_dri.so; do
    if grep -Fq "/usr/lib64/dri/$dri" <<<"$mesa_amd_files"; then
        printf 'verify-usb: TMOS AMD Mesa RPM must not ship software DRI driver %s.\n' "$dri" >&2; exit 1;
    fi
done
for dri in virtio_gpu_dri.so vmwgfx_dri.so virtio_gpu_drv_video.so; do
    if grep -Fq "/usr/lib64/dri/$dri" <<<"$mesa_amd_files"; then
        printf 'verify-usb: TMOS AMD Mesa RPM must not ship VM GPU driver %s.\n' "$dri" >&2; exit 1;
    fi
done
for runtime in '/usr/lib64/libRusticlOpenCL.so' '/etc/OpenCL/vendors/tmos-rusticl.icd'; do
    grep -Fq "$runtime" <<<"$mesa_amd_files" || {
        printf 'verify-usb: TMOS AMD Mesa RPM is missing OpenCL runtime %s.\n' "$runtime" >&2; exit 1;
    }
done
grep -Eq '^/usr/lib64/clc[^/]*/[^/]+-amdgcn-mesa-mesa3d[.]bc$' <<<"$mesa_amd_files" || {
    echo 'verify-usb: TMOS AMD Mesa RPM is missing the Rusticl AMD libclc runtime bitcode.' >&2; exit 1;
}
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-vm-mesa.rpm >"$work/tmos-vm-mesa.rpm"
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-vm-mesa.rpm.sha256 >"$work/tmos-vm-mesa.rpm.sha256"
verify_advance packages
verify_relative_checksum_name "$work/tmos-vm-mesa.rpm.sha256" tmos-vm-mesa.rpm || exit 1
(cd "$work" && sha256sum --check tmos-vm-mesa.rpm.sha256) || {
    echo 'verify-usb: TMOS VM Mesa RPM checksum does not match the staged package.' >&2; exit 1;
}
vm_mesa_requires=$(rpm -qp --requires "$work/tmos-vm-mesa.rpm")
if grep -q '^pkgconfig(' <<<"$vm_mesa_requires"; then
    echo 'verify-usb: TMOS VM Mesa RPM requires build-only pkgconfig packages absent from the offline snapshot.' >&2; exit 1;
fi
verify_advance packages
vm_provides=$(rpm -qp --provides "$work/tmos-vm-mesa.rpm")
grep -Fq 'libgbm.so.1()(64bit)' <<<"$vm_provides" && \
grep -Eq '^mesa-libGL\(x86-64\) = [0-9]' <<<"$vm_provides" || {
    echo 'verify-usb: TMOS VM Mesa RPM is missing GBM or the mesa-libGL capability.' >&2; exit 1;
}
vm_files=$(rpm -qlp "$work/tmos-vm-mesa.rpm")
grep -Eq '^/usr/lib64/libvulkan_lvp[.]so' <<<"$vm_files" || {
    echo 'verify-usb: TMOS VM Mesa RPM is missing software Vulkan (lavapipe).' >&2; exit 1;
}
grep -Fq '/usr/share/vulkan/icd.d/lvp_icd.x86_64.json' <<<"$vm_files" || {
    echo 'verify-usb: TMOS VM Mesa RPM is missing the lavapipe Vulkan ICD.' >&2; exit 1;
}
grep -Fq '/usr/lib64/libGLX_mesa.so.0' <<<"$vm_files" || {
    echo 'verify-usb: TMOS VM Mesa RPM is missing the GLX vendor library (OpenGL).' >&2; exit 1;
}
for dri in swrast_dri.so kms_swrast_dri.so; do
    grep -Fq "/usr/lib64/dri/$dri" <<<"$vm_files" || {
        printf 'verify-usb: TMOS VM Mesa RPM is missing software DRI driver %s.\n' "$dri" >&2; exit 1;
    }
done
for dri in radeonsi_dri.so iris_dri.so radeonsi_drv_video.so; do
    if grep -Fq "/usr/lib64/dri/$dri" <<<"$vm_files"; then
        printf 'verify-usb: TMOS VM Mesa RPM must not ship real-GPU driver %s.\n' "$dri" >&2; exit 1;
    fi
done
rpm -qp --qf '%{NAME}' "$work/tmos-vm-mesa.rpm" | grep -Fxq tmos-vm-mesa || {
    echo 'verify-usb: VM Mesa package has the wrong name.' >&2; exit 1;
}
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-libva.rpm >"$work/tmos-libva.rpm"
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-libva.rpm.sha256 >"$work/tmos-libva.rpm.sha256"
verify_advance packages
verify_relative_checksum_name "$work/tmos-libva.rpm.sha256" tmos-libva.rpm || exit 1
(cd "$work" && sha256sum --check tmos-libva.rpm.sha256) || {
    echo 'verify-usb: TMOS libva RPM checksum does not match the staged package.' >&2; exit 1;
}
verify_advance packages
libva_provides=$(rpm -qp --provides "$work/tmos-libva.rpm")
grep -Fq 'libva.so.2(VA_API_0.33.0)(64bit)' <<<"$libva_provides" && \
! rpm -qp --requires "$work/tmos-libva.rpm" | grep -Fq 'libGL.so.1' && \
! rpm -qlp "$work/tmos-libva.rpm" | grep -Eq '/libva-(x11|glx|wayland)[.]so' || {
    echo 'verify-usb: TMOS libva RPM is missing the DRM ABI or contains an X11/GLX/Wayland dependency.' >&2; exit 1;
}
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-ffmpeg.rpm >"$work/tmos-ffmpeg.rpm"
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-ffmpeg.rpm.sha256 >"$work/tmos-ffmpeg.rpm.sha256"
verify_advance packages
verify_relative_checksum_name "$work/tmos-ffmpeg.rpm.sha256" tmos-ffmpeg.rpm || exit 1
(cd "$work" && sha256sum --check tmos-ffmpeg.rpm.sha256) || {
    echo 'verify-usb: TMOS FFmpeg RPM checksum does not match the staged package.' >&2; exit 1;
}
verify_advance packages
ffmpeg_files=$(rpm -qlp "$work/tmos-ffmpeg.rpm")
verify_advance packages
for media_tool in ffmpeg ffprobe ffplay; do
    grep -Fxq "/usr/bin/$media_tool" <<<"$ffmpeg_files" || {
        echo "verify-usb: TMOS FFmpeg RPM is missing $media_tool." >&2; exit 1;
    }
    verify_advance packages
done
rpm -qp --provides "$work/tmos-ffmpeg.rpm" | grep -Eq '^libavcodec[.]so[.][0-9]+[(][)][(]64bit[)]$' || {
    echo 'verify-usb: TMOS FFmpeg RPM does not provide its libavcodec shared library.' >&2; exit 1;
}
verify_advance packages
if rpm -qp --requires "$work/tmos-ffmpeg.rpm" | grep -Eq 'ocl-icd|libOpenCL'; then
    echo 'verify-usb: TMOS FFmpeg RPM still requires OpenCL; OpenCL is AMD-only and unused by TMS/TMV.' >&2; exit 1;
fi
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-tms-kms.rpm >"$work/tmos-tms-kms.rpm"
verify_advance packages
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/packages/tmos-tms-kms.rpm.sha256 >"$work/tmos-tms-kms.rpm.sha256"
verify_advance packages
verify_relative_checksum_name "$work/tmos-tms-kms.rpm.sha256" tmos-tms-kms.rpm || exit 1
(cd "$work" && sha256sum --check tmos-tms-kms.rpm.sha256) || {
    echo 'verify-usb: TMS KMS broker RPM checksum does not match the staged package.' >&2; exit 1;
}
verify_advance packages
kms_files=$(rpm -qlp "$work/tmos-tms-kms.rpm")
grep -Fxq /usr/libexec/tmos/tms-kms-broker <<<"$kms_files" || {
    echo 'verify-usb: TMS KMS broker RPM is missing its privileged broker binary.' >&2; exit 1;
}
grep -Fxq /usr/lib/systemd/system/tms-kms-broker.service <<<"$kms_files" && \
grep -Fxq /usr/share/polkit-1/actions/com.tmos.tms.capture-screen.policy <<<"$kms_files" || {
    echo 'verify-usb: TMS KMS broker RPM is missing its systemd service or Polkit policy.' >&2; exit 1;
}
mkdir -p "$work/tms-kms-rpm"
(cd "$work/tms-kms-rpm" && rpm2cpio "$work/tmos-tms-kms.rpm" | cpio -idm --quiet)
kms_unit="$work/tms-kms-rpm/usr/lib/systemd/system/tms-kms-broker.service"
grep -Eq '^CapabilityBoundingSet=.*[[:space:]]CAP_SYS_ADMIN([[:space:]]|$)' "$kms_unit" && \
grep -Fq 'NoNewPrivileges=yes' "$kms_unit" && \
grep -Fxq 'DeviceAllow=char-drm rw' "$kms_unit" && \
grep -Fxq 'DevicePolicy=closed' "$kms_unit" && \
grep -Fxq 'PrivateDevices=no' "$kms_unit" && \
grep -Fq 'ProtectSystem=strict' "$kms_unit" || {
    echo 'verify-usb: TMS KMS broker unit is missing required DRM access or systemd sandbox restrictions.' >&2; exit 1;
}
verify_advance packages 2
if grep -Fq 'squashfs-root/repo/amd/ffmpeg/' <<<"$tree"; then
    echo 'verify-usb: FFmpeg is still duplicated as loose files instead of its RPM.' >&2; exit 1;
fi
verify_advance packages
initrd_installer=$(lsinitrd --file usr/libexec/tt-install-target "$work/images/initramfs.img")
# tt-install-target now contains the *target* GRUB background setting. The
# live installer's own loader is the extracted /boot/grub/grub.cfg, so check
# that file for any background image instead of the target helper script.
if grep -Fq 'GRUB_BACKGROUND=' "$work/boot/grub/grub.cfg" ||
   grep -Fq 'background_image' "$work/boot/grub/grub.cfg"; then
    echo 'verify-usb: the installer must keep the GRUB loader background black.' >&2; exit 1;
fi
verify_advance live
verify_advance packages
media_excludes='mesa-dri-drivers*,mesa-vulkan-drivers*,mesa-va-drivers*,mesa-vdpau-drivers*,ffmpeg*,compat-ffmpeg*,libavcodec*,libavdevice*,libavfilter*,libavformat*,libavutil*,libpostproc*,libswresample*,libswscale*,openh264*,gcr,gcr3'
verify_mark packages
verify_advance installer
# The TD branch ships no legacy GNOME installer payload. Every non-GNOME check
# still runs; only the GNOME media/profile checks below are gated.
gnome_payload=0
if [[ -s "$work/gnome.sh" ]]; then
    gnome_payload=1
else
    echo 'verify-usb: legacy GNOME installer payload is absent; checking TD media only.' >&2
    VERIFY_PROGRESS_TOTAL[installer]=1
    VERIFY_PROGRESS_TOTAL[apps]=14
fi
if ((gnome_payload)); then
grep -Fq "show-banners=true" "$work/gnome.sh" && \
grep -Fq "/org/gnome/desktop/notifications/show-banners" "$work/gnome.sh" || {
    echo 'verify-usb: Do Not Disturb must default off and its banners setting must be locked.' >&2; exit 1;
}
verify_advance installer
grep -Fq '/org/gnome/desktop/input-sources/xkb-options' "$work/gnome.sh" || {
    echo 'verify-usb: GNOME profile must lock xkb-options while retaining Ctrl+Space language switching.' >&2; exit 1;
}
verify_advance installer
grep -Fq "xkb-options=['grp:ctrl_space_toggle', 'lv3:ralt_alt']" "$work/gnome.sh" || {
    echo 'verify-usb: GNOME profile must set Alternate Characters Key to None and use Ctrl+Space for language switching.' >&2; exit 1;
}
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/install/hide-gnome-system-rows.js >"$work/hide-gnome-system-rows.js"
cat >"$work/system-panel.ui" <<'UI'
<interface>
 <object class="CcListRow" id="region_row"><property name="title">Region &amp; Language</property></object>
 <object class="CcListRow" id="datetime_row"><property name="title">Date &amp; Time</property><property name="visible">true</property></object>
 <child><object class="CcListRow"><property name="title">Secure Shell</property></object></child>
</interface>
UI
node "$work/hide-gnome-system-rows.js" "$work/system-panel.ui" "$work/system-panel-hidden.ui"
for row_id in region_row datetime_row; do
    grep -Fq "id=\"$row_id\"" "$work/system-panel-hidden.ui" && \
    grep -Fq '<property name="visible">false</property>' "$work/system-panel-hidden.ui" || {
        echo "verify-usb: generated Settings overlay did not hide $row_id while retaining its object ID." >&2; exit 1;
    }
done
if grep -Fq 'Secure Shell' "$work/system-panel-hidden.ui"; then
    echo 'verify-usb: generated Settings overlay retained the Secure Shell row.' >&2; exit 1;
fi
verify_advance installer 5
grep -Fq 'tmos-installer.log' <<<"$initrd_installer" && \
grep -Fq 'tee -a "$installer_log"' <<<"$initrd_installer" || {
    echo 'verify-usb: installer console log is not retained on the installed system.' >&2; exit 1;
}
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/tmos/supported-shell-versions.json >"$work/supported-shell-versions.json" && \
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/tmos/gnome-target-manifest.json >"$work/gnome-target-manifest.json" && \
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/gnome-shell/extensions/topbar-appgrid@local/metadata.json >"$work/extension-metadata.json" || {
    echo 'verify-usb: supported GNOME Shell version registry or extension metadata is missing.' >&2; exit 1;
}
node - "$work/supported-shell-versions.json" "$work/gnome-target-manifest.json" "$work/extension-metadata.json" <<'NODE'
const fs = require('node:fs');
const [registryPath, targetManifestPath, metadataPath] = process.argv.slice(2);
const registry = JSON.parse(fs.readFileSync(registryPath, 'utf8'));
const target = JSON.parse(fs.readFileSync(targetManifestPath, 'utf8'));
const metadata = JSON.parse(fs.readFileSync(metadataPath, 'utf8'));
if (JSON.stringify(metadata['shell-version']) !== JSON.stringify(registry.supportedShellMajors.map(String))) {
  console.error('verify-usb: extension shell-version metadata differs from the shared compatibility registry.');
  process.exit(1);
}
if (!registry.supportedShellMajors.includes(target.shellMajor) ||
    target.shellMajor !== Number.parseInt(target.shellVersion.split('.')[0], 10) ||
    !target.mutterVersion || !target.gjsVersion) {
  console.error('verify-usb: target GNOME manifest is outside the supported registry or missing target runtime versions.');
  process.exit(1);
}
NODE
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/gnome-shell/extensions/topbar-appgrid@local/gnome-compat.js >"$work/gnome-compat.js" || {
    echo 'verify-usb: GNOME compatibility adapter is missing.' >&2; exit 1;
}
grep -Fq 'global.compositor?.get_laters?.()' "$work/gnome-compat.js" && \
grep -Fq 'popup.close({animate})' "$work/gnome-compat.js" || {
    echo 'verify-usb: GNOME 51 Meta.Laters or popup API adapter is missing.' >&2; exit 1;
}
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/gnome-shell/extensions/topbar-appgrid@local/extension.js >"$work/extension.js"
verify_advance installer
grep -Fq "'_shiftState'" "$work/extension.js" && \
grep -Fq "'animateToOverview'" "$work/extension.js" && \
grep -Fq 'ControlsState.APP_GRID' "$work/extension.js" || {
    echo 'verify-usb: GNOME extension does not block Super-driven or direct transitions into App Grid.' >&2; exit 1;
}
grep -Fq "NoDisplay', true" "$work/extension.js" && \
grep -Fq 'gnome-${panel}-panel.desktop' "$work/extension.js" && \
grep -Fq 'keyFile.load_from_file' "$work/extension.js" || {
    echo 'verify-usb: Mouse app override must preserve GNOME metadata and hide the shortcut with NoDisplay.' >&2; exit 1;
}
grep -Fq '_hideDoNotDisturb' "$work/extension.js" && \
grep -Fq 'quickSettings?._doNotDisturb' "$work/extension.js" && \
grep -Fq '_doNotDisturbRetrySource' "$work/extension.js" || {
    echo 'verify-usb: extension must hide only the Do Not Disturb indicator among quick settings.' >&2; exit 1;
}
grep -Fq 'WorkspaceBackground.prototype' "$work/extension.js" || {
    echo 'verify-usb: TMC wallpaper must be bound to GNOME workspace backgrounds.' >&2; exit 1;
}
grep -Fq '_disableScreencastButton' "$work/extension.js" && \
grep -Fq 'this._castButton.set({visible: false, reactive: false})' "$work/extension.js" || {
    echo 'verify-usb: the GNOME screenshot UI must hide the screen-recording button.' >&2; exit 1;
}
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/gnome-shell/extensions/topbar-appgrid@local/stylesheet.css >"$work/stylesheet.css" || {
    echo 'verify-usb: the GNOME shell theme stylesheet is missing.' >&2; exit 1;
}
grep -Fq 'background-gradient-direction: vertical' "$work/stylesheet.css" && \
grep -Fq 'screenshot-ui-capture-button' "$work/stylesheet.css" || {
    echo 'verify-usb: the screenshot UI must keep a visible frosted fill and controls.' >&2; exit 1;
}
if grep -q 'text-shadow: 0 0' "$work/stylesheet.css"; then
    echo 'verify-usb: the shell theme still adds a black text shadow.' >&2; exit 1;
fi
verify_advance installer
for hidden_panel in applications background datetime region wellbeing; do
    grep -Fq "'$hidden_panel':" "$work/extension.js" || {
        echo "verify-usb: GNOME extension does not hide the $hidden_panel Settings panel." >&2; exit 1;
    }
    verify_advance installer
done
if grep -Fq "'keyboard': 'Keyboard'" "$work/extension.js" || \
    ! grep -Fq "_removeSettingsPanelOverride('keyboard')" "$work/extension.js"; then
    echo 'verify-usb: GNOME extension must keep Keyboard settings visible and remove stale hidden-panel overrides.' >&2
    exit 1
fi
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/gnome-shell/extensions/topbar-appgrid@local/wallpaper-player.js >"$work/wallpaper-player.js" || {
    echo 'verify-usb: GNOME extension wallpaper player is missing.' >&2; exit 1;
}
grep -Fq 'frameOutputs' "$work/wallpaper-player.js" || {
    echo 'verify-usb: TMC animated wallpaper frame output must be shared across workspace miniatures.' >&2; exit 1;
}
verify_advance installer
grep -Fq "const FRAME_RATE = 30" "$work/wallpaper-player.js" && \
grep -Fq 'PrepareForSleep' "$work/wallpaper-player.js" && \
grep -Fq 'global.backend?.get_monitor_manager?.()' "$work/wallpaper-player.js" || {
    echo 'verify-usb: animated wallpaper playback must loop at 30 fps and pause for system sleep.' >&2; exit 1;
}
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/etc/dconf/db/local.d/10-tmos-power-button >"$work/tmos-power-button.dconf"
grep -Fq "power-button-action='interactive'" "$work/tmos-power-button.dconf" || {
    echo 'verify-usb: GNOME power button must open its interactive confirmation.' >&2; exit 1;
}
grep -Fq "power-static=['XF86PowerOff']" "$work/tmos-power-button.dconf" || {
    echo 'verify-usb: the physical power key binding must be preserved for GNOME.' >&2; exit 1;
}
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/etc/dconf/db/local.d/locks/10-tmos-power-button >"$work/tmos-power-button.locks"
grep -Fxq '/org/gnome/settings-daemon/plugins/power/power-button-action' "$work/tmos-power-button.locks" || {
    echo 'verify-usb: GNOME users must not be able to disable the interactive power-button action.' >&2; exit 1;
}
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/etc/polkit-1/rules.d/80-tmos-power-auth.rules >"$work/tmos-power-auth.rules"
grep -Fq 'org.freedesktop.login1.power-off' "$work/tmos-power-auth.rules" && \
grep -Fq 'polkit.Result.AUTH_ADMIN' "$work/tmos-power-auth.rules" || {
    echo 'verify-usb: GNOME shutdown must request fresh administrator authentication.' >&2; exit 1;
}
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/libexec/tmos-apply-gdm-wallpaper >"$work/tmos-apply-gdm-wallpaper" && \
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/etc/polkit-1/rules.d/60-tmos-gdm-wallpaper.rules >"$work/gdm-wallpaper.rules" && \
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/tmos/gdm-shell-gdm/tmosWallpaper.js >"$work/gdm-wallpaper-player.js" || {
    echo 'verify-usb: GDM wallpaper helper, PolicyKit rule, or player overlay is missing.' >&2; exit 1;
}
verify_advance installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/gnome/usr/share/tmos/wallpapers.json >"$work/wallpapers.json" && \
node - "$work/wallpapers.json" <<'JS'
const fs = require('node:fs');
const items = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
if (!Array.isArray(items) || !items.length || items.some((item) => !/^[a-f0-9]{64}$/.test(item.id)))
  throw new Error('Invalid system wallpaper manifest');
JS
verify_advance installer
if grep -Eq 'mesa-libGL[.]i686|dnf install[^#]*mesa-' "$work/gnome.sh"; then
    echo 'verify-usb: GNOME installation still requests Fedora Mesa packages.' >&2; exit 1;
fi
verify_advance installer
fi
verify_mark installer
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/apps/app-versions.json >"$work/app-versions.json"
verify_advance apps
node - "$work/app-versions.json" >"$work/required-apps" <<'JS'
const fs = require('node:fs');
const versions = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
for (const app of ['tmb', 'tmc', 'tmf', 'tml', 'tms', 'tmt', 'tmv']) {
    const version = versions[app];
    if (typeof version !== 'string' || !/^[A-Za-z0-9][A-Za-z0-9._+-]*$/.test(version))
        throw new Error(`Invalid version for ${app}`);
    console.log(`squashfs-root/repo/apps/${app}-${version}.tar.gz`);
}
JS
verify_advance apps
if grep -Eq '^squashfs-root/repo/apps/tmg-[^/]+[.]tar[.]gz$' <<<"$tree"; then
    echo 'verify-usb: TMG was removed from the product but its bundle is still on the media.' >&2
    exit 1
fi
verify_advance apps
while IFS= read -r required; do
    grep -Fqx "$required" <<<"$tree" || { printf 'verify-usb: missing app archive: %s\n' "$required" >&2; exit 1; }
    verify_advance apps
done <"$work/required-apps"
tmt_version=$(node -e 'const v=JSON.parse(require("node:fs").readFileSync(process.argv[1],"utf8")).tmt; if(typeof v!=="string")process.exit(1); process.stdout.write(v);' "$work/app-versions.json")
verify_advance apps
tmt_archive="$work/tmt-$tmt_version.tar.gz"
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" "repo/apps/tmt-$tmt_version.tar.gz" >"$tmt_archive"
node "$ROOT/App/TMT/validate-web-bundle.cjs" --archive "$tmt_archive"
verify_advance apps
tms_version=$(node -e 'const v=JSON.parse(require("node:fs").readFileSync(process.argv[1],"utf8")).tms; if(typeof v!=="string")process.exit(1); process.stdout.write(v);' "$work/app-versions.json")
verify_advance apps
tms_archive="$work/tms-$tms_version.tar.gz"
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" "repo/apps/tms-$tms_version.tar.gz" >"$tms_archive"
mkdir -p "$work/tms-package"
tar -xzf "$tms_archive" -C "$work/tms-package"
"$ROOT/App/TMS/scripts/check-native-bridge.sh" "$work/tms-package/tms-$tms_version/tms"
verify_advance apps
if ((gnome_payload)); then
    grep -Fq 'find "$apps_root" -type f -exec chmod a+r {} +' "$work/gnome.sh" || {
        echo 'verify-usb: GNOME installer does not normalize app bundle permissions.' >&2; exit 1;
    }
    verify_advance apps
    for app in tmc tmf tml tms tmt tmv; do
        unit="squashfs-root/repo/gnome/etc/systemd/user/tmos-$app-server.service"
        grep -Fqx "$unit" <<<"$tree" || {
            echo "verify-usb: missing resident server unit: $unit" >&2; exit 1;
        }
        verify_advance apps
    done
fi
verify_mark apps
# Real hardware needs its modules/firmware after switch-root, not only the
# e1000 device used in older QEMU tests. Check the shipped nested live image.
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" images/LiveOS/rootfs.squashfs >"$work/live-root.squashfs"
verify_advance live
live_tree=$(run_squashfs_tool "$UNSQUASHFS" -l -no-progress "$work/live-root.squashfs")
verify_advance live
for required in etc/modprobe.d/tmos-gpu-policy.conf \
    etc/systemd/logind.conf.d/90-tmos-power-key.conf; do
    grep -Fqx "squashfs-root/$required" <<<"$live_tree" || {
        printf 'verify-usb: missing live hardware helper: %s\n' "$required" >&2; exit 1;
    }
    verify_advance live
done
run_squashfs_tool "$SQFSCAT" "$work/live-root.squashfs" etc/systemd/logind.conf.d/90-tmos-power-key.conf >"$work/power-key.conf"
grep -Fq 'HandlePowerKey=poweroff' "$work/power-key.conf" && \
grep -Fq 'PowerKeyIgnoreInhibited=no' "$work/power-key.conf" || {
    echo 'verify-usb: live installer power-button shutdown policy is incomplete.' >&2; exit 1;
}
verify_advance live
run_squashfs_tool "$SQFSCAT" "$work/live-root.squashfs" usr/libexec/tt-install-dnf-progress.sh >"$work/tt-install-dnf-progress.sh"
run_squashfs_tool "$SQFSCAT" "$work/live-root.squashfs" usr/libexec/tt-install-target >"$work/tt-install-target"
grep -Fq 'TT_DNF_PROGRESS_DOWNLOAD_MAX' "$work/tt-install-dnf-progress.sh" && \
grep -Fq 'source /usr/libexec/tt-install-dnf-progress.sh' "$work/tt-install-target" || {
    echo 'verify-usb: live installer is missing the DNF aggregate progress helper.' >&2; exit 1;
}
verify_advance live
run_squashfs_tool "$SQFSCAT" "$work/live-root.squashfs" usr/bin/tt-installer >"$work/tt-installer"
verify_advance live
grep -aFq 'STEP / PROGRESS' "$work/tt-installer" && \
grep -aFq 'STATE' "$work/tt-installer" && \
grep -aFq 'Progress' "$work/tt-installer" || {
    echo 'verify-usb: live installer is missing its step-status table or progress indicator.' >&2; exit 1;
}
verify_advance live
grep -aFq 'Installation failed during %s (exit %d).' "$work/tt-installer" || {
    echo 'verify-usb: live installer does not report the failed step and exit code.' >&2; exit 1;
}
verify_advance live
grep -aFq '/run/install/installer.log' "$work/tt-installer" || {
    echo 'verify-usb: live installer does not report the live log path.' >&2; exit 1;
}
verify_advance live
grep -aFq '/var/log/tmos-installer.log' "$work/tt-installer" || {
    echo 'verify-usb: live installer does not report the installed-system log path.' >&2; exit 1;
}
verify_advance live
if grep -aFq 'Press L to view full log' "$work/tt-installer" || \
    grep -aFq 'Ctrl+C interrupt' "$work/tt-installer"; then
    echo 'verify-usb: live installer still contains removed log-view or interrupt instructions.' >&2; exit 1;
fi
verify_advance live
run_squashfs_tool "$SQFSCAT" "$work/live-root.squashfs" usr/share/plymouth/themes/tmos-installer/tmos-installer.script >"$work/tmos-installer.script"
verify_advance live
lsinitrd --file usr/share/plymouth/themes/tmos-installer/tmos-installer.script "$work/images/initramfs.img" >"$work/initrd-tmos-installer.script"
verify_advance live
cmp -s "$work/initrd-tmos-installer.script" "$work/tmos-installer.script" || {
    echo 'verify-usb: initramfs and live root contain different installer Plymouth scripts.' >&2; exit 1;
}
verify_advance live
# The live default is the firmware-background (BGRT) installer theme: the OEM
# logo stays on screen while the TMOS watermark is drawn over it, so there is
# no black frame between firmware and TMOS. Both the initramfs and the live
# root must carry the theme and the two-step label renderers it needs.
run_squashfs_tool "$SQFSCAT" "$work/live-root.squashfs" etc/plymouth/plymouthd.conf >"$work/live-plymouthd.conf"
grep -Fxq 'Theme=tmos-installer-bgrt' "$work/live-plymouthd.conf" || {
    echo 'verify-usb: the live root does not default to the BGRT installer Plymouth theme.' >&2; exit 1;
}
grep -Fqx 'squashfs-root/usr/share/plymouth/themes/tmos-installer-bgrt/tmos-installer-bgrt.plymouth' <<<"$live_tree" || {
    echo 'verify-usb: the live root is missing the BGRT installer Plymouth theme.' >&2; exit 1;
}
verify_advance live
lsinitrd --file etc/plymouth/plymouthd.conf "$work/images/initramfs.img" >"$work/initrd-plymouthd.conf"
grep -Fxq 'Theme=tmos-installer-bgrt' "$work/initrd-plymouthd.conf" || {
    echo 'verify-usb: the installer initramfs does not default to the BGRT installer Plymouth theme.' >&2; exit 1;
}
for asset in usr/share/plymouth/themes/tmos-installer-bgrt/tmos-installer-bgrt.plymouth \
             usr/share/plymouth/themes/tmos-installer-bgrt/watermark.png \
             usr/lib64/plymouth/two-step.so; do
    lsinitrd --file "$asset" "$work/images/initramfs.img" >"$work/initrd-bgrt-${asset##*/}"
    [[ -s "$work/initrd-bgrt-${asset##*/}" ]] || {
        echo "verify-usb: the installer initramfs is missing $asset for the OEM-logo splash." >&2; exit 1;
    }
done
grep -Fq 'ModuleName=two-step' "$work/initrd-bgrt-tmos-installer-bgrt.plymouth" && \
grep -Fq 'UseFirmwareBackground=false' "$work/initrd-bgrt-tmos-installer-bgrt.plymouth" || {
    echo 'verify-usb: the installer BGRT theme is not a firmware-background two-step theme.' >&2; exit 1;
}
verify_advance live
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/plymouth/tmos/tmos.plymouth >"$work/tmos.plymouth"
verify_advance live
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/plymouth/tmos/tmos.script >"$work/tmos.script"
verify_advance live
grep -Fq 'ModuleName=script' "$work/tmos.plymouth" && \
grep -Fq 'ScriptFile=/usr/share/plymouth/themes/tmos/tmos.script' "$work/tmos.plymouth" || {
    echo 'verify-usb: installed-system theme is not the static script theme.' >&2; exit 1;
}
verify_advance live
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/plymouth/tmos-server/tmos-server.plymouth >"$work/tmos-server.plymouth"
verify_advance live
run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/plymouth/tmos-server/tmos-server.script >"$work/tmos-server.script"
verify_advance live
grep -Fq 'ModuleName=script' "$work/tmos-server.plymouth" && \
grep -Fq 'ScriptFile=/usr/share/plymouth/themes/tmos-server/tmos-server.script' "$work/tmos-server.plymouth" || {
    echo 'verify-usb: Server theme is not the static script theme.' >&2; exit 1;
}
for bgrt_theme in tmos-bgrt tmos-server-bgrt; do
    for asset in "$bgrt_theme.plymouth" watermark.png animation-0001.png throbber-0001.png; do
        run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" \
            "repo/plymouth/$bgrt_theme/$asset" >"$work/$bgrt_theme-${asset##*/}"
        [[ -s "$work/$bgrt_theme-${asset##*/}" ]] || {
            echo "verify-usb: $bgrt_theme is missing $asset." >&2; exit 1;
        }
    done
    grep -Fq 'ModuleName=two-step' "$work/$bgrt_theme-$bgrt_theme.plymouth" && \
    grep -Fq 'UseFirmwareBackground=false' "$work/$bgrt_theme-$bgrt_theme.plymouth" || {
        echo "verify-usb: $bgrt_theme is not a firmware-background two-step theme." >&2
        exit 1
    }
done
verify_advance live
for theme_script in "$work/tmos-installer.script" "$work/tmos.script" "$work/tmos-server.script"; do
    if grep -Eiq 'loader|spinner|haze|intro\.tick|SetRefreshRate|Math\.(Sin|Cos)|\.Scale\(' "$theme_script"; then
        echo 'verify-usb: a Plymouth theme still contains animation logic or loading artwork.' >&2; exit 1;
    fi
done
grep -Fq 'INSTALLER' "$work/tmos-installer.script" || {
    echo 'verify-usb: installer splash is missing its static INSTALLER label.' >&2; exit 1;
}
verify_advance live
if ! run_squashfs_tool "$SQFSCAT" "$work/media.squashfs" repo/branding/usr/share/tmos/branding/boot/grub2/tmos-grub.png >"$work/tmos-grub.png"; then
    echo 'verify-usb: GRUB background artwork is missing from the branding payload.' >&2
    exit 1
fi
[[ -s $work/tmos-grub.png ]] || {
    echo 'verify-usb: GRUB background artwork is empty.' >&2; exit 1;
}
[[ $(head -c 8 "$work/tmos-grub.png" | od -An -tx1 | tr -d ' \n') == 89504e470d0a1a0a ]] || {
    echo 'verify-usb: GRUB background is not a PNG image.' >&2; exit 1;
}
grep -Fq 'Image.Text("SERVER", 1, 1, 1, 1, "Sans Bold 26")' "$work/tmos-server.script" || {
    echo 'verify-usb: Server splash is missing its large, white static SERVER label.' >&2; exit 1;
}
verify_advance live
if grep -Eq '^squashfs-root/usr/lib/modules/[^/]+/kernel/drivers/gpu/drm/(amd|i915|xe|nouveau|radeon|ast|mgag200|udl|gud|vgem|virtio|qxl|vmwgfx|vboxvideo|hyperv|vkms|cirrus|gma500)/' <<<"$live_tree" || \
   grep -Eq '^squashfs-root/usr/lib/modules/[^/]+/kernel/drivers/gpu/drm/tiny/(bochs|cirrus|vkms|hyperv)' <<<"$live_tree"; then
    echo 'verify-usb: a native/VM GPU driver is present in the simpledrm-only live root.' >&2; exit 1;
fi
verify_advance live
if grep -Eq '^squashfs-root/usr/lib/modules/[^/]+/kernel/drivers/gpu/drm/nouveau/' <<<"$live_tree" || \
    grep -Eq '^squashfs-root/usr/lib/firmware/nvidia/' <<<"$live_tree"; then
    echo 'verify-usb: unsupported NVIDIA/Nouveau driver or firmware is still present in the live image.' >&2; exit 1;
fi
verify_advance live
if grep -Eq '^squashfs-root/usr/lib/firmware/(amdgpu|i915|xe)/' <<<"$live_tree"; then
    echo 'verify-usb: GPU firmware is still present in the TTY-only live root.' >&2; exit 1;
fi
verify_advance live
run_squashfs_tool "$SQFSCAT" "$work/live-root.squashfs" etc/modprobe.d/tmos-gpu-policy.conf >"$work/live-gpu-policy.conf"
grep -Fq 'blacklist amdgpu' "$work/live-gpu-policy.conf" && \
grep -Fq 'blacklist i915' "$work/live-gpu-policy.conf" || {
    echo 'verify-usb: live GPU policy does not blacklist amdgpu/i915.' >&2; exit 1;
}
verify_advance live
if grep -Eq '^squashfs-root/usr/lib/modules/[^/]+/kernel/drivers/net/' <<<"$live_tree" || \
   grep -Eq '^squashfs-root/usr/lib/firmware/(rtl_nic|sof|sof-tplg)/' <<<"$live_tree"; then
    echo 'verify-usb: network/audio firmware or drivers are present in the TTY-only live root.' >&2; exit 1;
fi
verify_advance live
if grep -Eq '^squashfs-root/usr/lib/modules/[^/]+/kernel/(sound|drivers/soundwire)/' <<<"$live_tree"; then
    echo 'verify-usb: audio drivers are still present in the TTY-only live root.' >&2; exit 1;
fi
verify_advance live
assert_firmware_allowlist "$live_tree" 'live root'
verify_advance live
if grep -Eq '^squashfs-root/usr/lib/modules/[^/]+/kernel/(drivers/net/wireless|drivers/staging/rtl8723bs|net/wireless|net/mac80211)/' <<<"$live_tree"; then
    echo 'verify-usb: Wi-Fi kernel modules are still present in the live image.' >&2; exit 1;
fi
verify_advance live
printf 'Verified live Ethernet drivers, firmware, and startup helper.\n'
verify_mark live
read -r expected_hash _ <"$IMAGE.sha256"
verify_advance checksum
actual_hash=$(sha256sum "$IMAGE")
verify_advance checksum
[[ $expected_hash == "${actual_hash%% *}" ]] || { echo 'verify-usb: checksum mismatch.' >&2; exit 1; }
verify_advance checksum
verify_mark checksum
printf 'Verified single-partition UEFI USB image: %s\n' "$IMAGE"
