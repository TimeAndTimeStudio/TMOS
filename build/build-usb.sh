#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
source "$TMOS_REPO_ROOT/build/build-lock.sh"
: "${TMOS_CLI_SUDO_POLICY:=required}"
export TMOS_CLI_SUDO_POLICY
tmos_acquire_image_build_lock
tma_ui_bootstrap 'TMOS BUILD BUILD USB' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD USB'
tma_plan_singleton "action-${BASHPID}-build-usb" 'TMOS BUILD BUILD USB'

# This step owns the weighted progress plan the renderer averages: the
# dependency re-runs below (Mesa, media stacks, RPM repacks, TMS pack) own
# the first 20% so the bar climbs from the first moment the step is visible,
# the SquashFS compression and the image write own the middle 60%, and the
# final multi-GB checksum owns the last 20% so the bar creeps to 100% while
# it runs instead of pinning at the 99% cap. Declare the whole plan before
# any work (dependency re-runs included) so the denominator is fixed up front.
USB_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $USB_STAGE ]]; then
    # Weighted plan. Dependency rebuilds own 18%, staging the remaining 2%,
    # compression 35%, image write 30% and the final checksum 15%. Every
    # sub-phase reports real work so the 17/20 stage moves instead of sitting
    # on one integer percent for minutes while payloads are rebuilt.
    tma_progress_phase "$USB_STAGE" usb-dep-amd-mesa 'Rebuild AMD Mesa payload' 3
    tma_progress_phase "$USB_STAGE" usb-dep-intel-mesa 'Rebuild Intel Mesa payload' 3
    tma_progress_phase "$USB_STAGE" usb-dep-vm-mesa 'Rebuild VM Mesa payload' 2
    tma_progress_phase "$USB_STAGE" usb-dep-libva 'Rebuild DRM libva payload' 1
    tma_progress_phase "$USB_STAGE" usb-dep-intel-media 'Rebuild Intel media payload' 2
    tma_progress_phase "$USB_STAGE" usb-dep-ffmpeg 'Rebuild FFmpeg payload' 3
    tma_progress_phase "$USB_STAGE" usb-dep-rpm 'Repack TMOS RPM payloads' 5
    tma_progress_phase "$USB_STAGE" usb-prepare 'Prepare USB staging' 2
    tma_progress_phase "$USB_STAGE" usb-compress 'Compress installer media' 34
    tma_progress_phase "$USB_STAGE" usb-image 'Write USB partition and files' 30
    tma_progress_phase "$USB_STAGE" usb-checksum 'Checksum USB image' 15
fi
# Dependency re-runs below (AMD Mesa, the conditional Intel media stack)
# re-declare their own phases. Guest relay records are keyed by
# TMOS_GUEST_STEP, so inside this step those child phases would land on this
# step's bar too and drag the weighted average to 100% before the real work
# starts. Keep child phase declarations silent for the rest of this script:
# the plan above is the only one this step reports.
export TMOS_USB_DEP_RERUN=1

# Advance the usb-prepare phase across the dependency re-runs below so the bar
# climbs from the first moment the step is visible instead of sitting at 0%
# until compression starts. Each call is a deterministic milestone (1..20,
# monotonic and unique) at a section boundary — no time-based estimates — and
# the phase is silent entirely when this script runs without a stage.
USB_PREPARE_STEP=0
usb_prepare_step() {
    [[ -n $USB_STAGE ]] || return 0
    USB_PREPARE_STEP=$((USB_PREPARE_STEP + 1))
    tma_progress_update "$USB_STAGE" usb-prepare "$USB_PREPARE_STEP" 20 steps counter
}

# Dependency builds print Ninja/Make progress lines; forward them through the
# auto parser so each payload rebuild advances its own weighted phase instead
# of leaving the stage at a single percentage until the whole group finishes.
usb_dep_run() {
    local phase=$1 label=$2
    shift 2
    if [[ -n $USB_STAGE ]]; then
        tma_tool_progress "$phase" "$label" auto items "$@"
    else
        "$@"
    fi
}
# Mark a dependency phase complete even when its script exits early on a cache
# hit (the phase would otherwise stay at 0% for the rest of the stage).
usb_dep_done() {
    [[ -n $USB_STAGE ]] || return 0
    tma_progress_update "$USB_STAGE" "$1" 1 1 tasks counter
}

# RPM repacks have no percentage output, so count completed packages: nine
# deterministic milestones (monotonic, no time-based estimates).
USB_RPM_TOTAL=9
USB_RPM_DONE=0
usb_rpm_run() {
    if [[ -n $USB_STAGE ]]; then
        tma_progress_update "$USB_STAGE" usb-dep-rpm "$((USB_RPM_DONE + 1))" "$USB_RPM_TOTAL" rpms counter
    fi
    "$@"
    USB_RPM_DONE=$((USB_RPM_DONE + 1))
}

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/config/release.conf"
OUT="$TMOS_TMOS_OUTPUT_ROOT/iso"
FFMPEG_PAYLOAD="${TMOS_FFMPEG_PAYLOAD_ROOT:-$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/ffmpeg/${TMOS_FFMPEG_TAG:-n9.0}/payload}"
# The host media cache ships RPMs, not the intermediate payload trees. When it
# supplied the full set, the payload rebuilds below must stay off so a cached
# image build never recompiles Mesa/Intel/FFmpeg.
media_from_cache=0
if [[ ${TMOS_MEDIA_FROM_CACHE:-0} == 1 ]]; then
    media_from_cache=1
    for cached_rpm in tmos-libva tmos-amd-mesa tmos-intel-mesa tmos-intel-media tmos-ffmpeg; do
        [[ -s "$TMOS_TMOS_OUTPUT_ROOT/packages/$cached_rpm.rpm" ]] || media_from_cache=0
    done
fi
# Cached media RPMs skip four of the nine repacks, so keep the phase honest.
((media_from_cache)) && USB_RPM_TOTAL=4
STAGE="$OUT/stage"
SIGNED_EFI="$TMOS_WORK_ROOT/TMOS/signed-uefi/EFI"
DIRECT_REPO_CONFIG="$ROOT/config/repos/fedora-direct.repo"
PLYMOUTH_THEME="$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos"
PLYMOUTH_SERVER_THEME="$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos-server"
PLYMOUTH_BGRT_THEME="$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos-bgrt"
PLYMOUTH_SERVER_BGRT_THEME="$TMOS_WORK_ROOT/TMOS/installer-artwork/tmos-server-bgrt"
INSTALLED_MANIFEST="${INSTALLED_MANIFEST:-$ROOT/config/packages/installed-system.txt}"
FEDORA_PAYLOAD="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload"
FEDORA_SIGNING_KEY="$FEDORA_PAYLOAD/keys/RPM-GPG-KEY-fedora-${TMOS_FEDORA_RELEASE:-44}-primary"
RUNTIME_RPM_MANIFEST="$FEDORA_PAYLOAD/rpm-manifest.sha256"
IMAGE="${USB_IMAGE_OUTPUT:-$TMOS_TMOS_OUTPUT_ROOT/usb/tmos-$DISTRO_VERSION-x86_64.img}"

[[ $TARGET_ARCH == x86_64 ]] || {
    printf 'build-usb: this project supports x86_64 only (configured: %s).\n' "$TARGET_ARCH" >&2
    exit 1
}
[[ $BOOT_MODE == uefi ]] || {
    printf 'build-usb: this project supports UEFI boot only (configured: %s).\n' "$BOOT_MODE" >&2
    exit 1
}

for tool in node dnf5 rpmkeys rpm2cpio cpio mformat mcopy parted createrepo_c curl sha256sum; do
    command -v "$tool" >/dev/null || {
        printf 'build-usb: required tool %s is missing. Run build/check-host.sh.\n' "$tool" >&2
        exit 1
    }
done
usb_prepare_step
node "$ROOT/build/generate-installer-splash.cjs"
bash "$ROOT/build/prepare-signed-uefi.sh"
[[ -s "$DIRECT_REPO_CONFIG" && -s "$INSTALLED_MANIFEST" && \
   -s "$PLYMOUTH_THEME/tmos.plymouth" && -s "$PLYMOUTH_THEME/tmos.script" && -s "$PLYMOUTH_THEME/watermark.png" && \
   -s "$PLYMOUTH_SERVER_THEME/tmos-server.plymouth" && -s "$PLYMOUTH_SERVER_THEME/tmos-server.script" && -s "$PLYMOUTH_SERVER_THEME/watermark.png" && \
   -s "$PLYMOUTH_BGRT_THEME/tmos-bgrt.plymouth" && -s "$PLYMOUTH_BGRT_THEME/watermark.png" && \
   -s "$PLYMOUTH_SERVER_BGRT_THEME/tmos-server-bgrt.plymouth" && -s "$PLYMOUTH_SERVER_BGRT_THEME/watermark.png" && \
   -s "$FEDORA_SIGNING_KEY" && -s "$RUNTIME_RPM_MANIFEST" ]] || {
    printf 'build-usb: Fedora Everything repo config, install manifest, Plymouth theme, Fedora %s signing key, or runtime RPM manifest is missing.\n' "${TMOS_FEDORA_RELEASE:-44}" >&2
    exit 1
}
usb_prepare_step

kernel=$(find "$OUT" -maxdepth 1 -type f -name 'vmlinuz-*' -print | sort -V | tail -n 1)
kernel_version=${kernel##*/vmlinuz-}
initramfs="$OUT/initramfs-$kernel_version.img"
[[ -s "$kernel" && -s "$initramfs" ]] || {
    printf 'build-usb: run build/build-initramfs.sh first.\n' >&2
    exit 1
}
[[ -s "$STAGE/images/LiveOS/rootfs.squashfs" ]] || {
    printf 'build-usb: live root image is missing. Run build/build-live-root.sh first.\n' >&2
    exit 1
}
usb_prepare_step
# A standalone USB build resolves and prepares Mesa here. A parent image build
# passes its already-resolved tag so the release cannot change mid-run.
if ((media_from_cache)); then
  usb_dep_done usb-dep-amd-mesa
  usb_dep_done usb-dep-intel-mesa
else
  usb_dep_run usb-dep-amd-mesa 'Rebuild AMD Mesa payload' bash "$ROOT/build/build-amd-mesa.sh"
  usb_dep_done usb-dep-amd-mesa
  if [[ -z ${TMOS_MESA_RESOLVED_TAG:-} ]]; then
    TMOS_MESA_RESOLVED_TAG=$(sed -nE 's/.*"tag":"([^"]+)".*/\1/p' \
      "$ROOT/gpu-amd/mesa/share/tmos/mesa-build-manifest.json")
    export TMOS_MESA_RESOLVED_TAG
  fi
  bash "$ROOT/build/verify-amd-mesa-payload.sh" "$ROOT/gpu-amd/mesa"
  usb_dep_run usb-dep-intel-mesa 'Rebuild Intel Mesa payload' bash "$ROOT/build/build-intel-mesa.sh"
  usb_dep_done usb-dep-intel-mesa
fi
usb_dep_run usb-dep-vm-mesa 'Rebuild VM Mesa payload' bash "$ROOT/build/build-vm-mesa.sh"
usb_dep_done usb-dep-vm-mesa
bash "$ROOT/build/verify-vm-mesa-payload.sh" "$ROOT/gpu-vm/mesa"
usb_prepare_step

# The main image workflow builds libva as its own top-level stage before FFmpeg.
# Keep the standalone USB entrypoint self-contained as well.
if [[ ${TMOS_LIBVA_READY:-0} != 1 ]]; then
  usb_dep_run usb-dep-libva 'Rebuild DRM libva payload' bash "$ROOT/build/build-libva.sh"
  usb_dep_done usb-dep-libva
  source "$ROOT/build/libva-sdk-env.sh"
  tmos_prepare_libva_sdk
  export TMOS_LIBVA_READY=1
else
  usb_dep_done usb-dep-libva
fi
usb_prepare_step
INTEL_MEDIA_PAYLOAD="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/intel-media/${TMOS_INTEL_MEDIA_TAG:-intel-media-26.2.4}-${TMOS_GMMLIB_TAG:-intel-gmmlib-22.10.0}/libva-${TMOS_LIBVA_VERSION:-2.23.0}/payload"
if ((media_from_cache == 0)) && [[ ! -s "$INTEL_MEDIA_PAYLOAD/usr/share/tmos/intel-media-build-manifest.json" ]]; then
  usb_dep_run usb-dep-intel-media 'Rebuild Intel media payload' bash "$ROOT/build/build-intel-media-stack.sh"
fi
usb_dep_done usb-dep-intel-media
usb_prepare_step

# Build the FFmpeg payload and matching build-only SDK every round from the
# versions selected before the image build began. A cached image build already
# carries tmos-ffmpeg.rpm, so it must not compile FFmpeg again.
if ((media_from_cache)); then
  usb_dep_done usb-dep-ffmpeg
else
  usb_dep_run usb-dep-ffmpeg 'Rebuild FFmpeg payload' bash "$ROOT/build/build-amd-media-stack.sh"
  usb_dep_done usb-dep-ffmpeg
  for app in ffmpeg ffprobe ffplay; do
    [[ -x "$FFMPEG_PAYLOAD/usr/bin/$app" ]] || {
      printf 'build-usb: AMD FFmpeg payload is missing %s.\n' "$app" >&2
      exit 1
    }
  done
fi
"$ROOT/build/refresh-live-installer.sh"
usb_prepare_step

rm -rf "$STAGE/repo"
mkdir -p "$STAGE/boot/grub" "$STAGE/images" "$STAGE/repo/keys" "$STAGE/repo/packages" "$STAGE/repo/plymouth"
# The installer mounts the USB and reads the target release and Fedora signing
# key from repo/keys before it can start an offline transaction.
install -D -m 0644 "$FEDORA_SIGNING_KEY" \
  "$STAGE/repo/keys/RPM-GPG-KEY-fedora-${TMOS_FEDORA_RELEASE:-44}-primary"
printf '%s\n' "${TMOS_FEDORA_RELEASE:-44}" >"$STAGE/repo/keys/fedora-release"
# Integrity manifest for the installer runtime snapshot (verify-usb checks it).
cp "$RUNTIME_RPM_MANIFEST" "$STAGE/repo/packages/installer-runtime-rpm-manifest.sha256"
# Package manifests the offline installer and verify-usb read from the medium.
install -m 0644 "$INSTALLED_MANIFEST" "$STAGE/repo/packages/installed-system.txt"
install -m 0644 "$ROOT/config/packages/amd-profile.txt" "$STAGE/repo/packages/amd-profile.txt"
usb_rpm_run bash "$ROOT/build/build-logos-rpm.sh"
usb_rpm_run bash "$ROOT/build/build-git-core-rpm.sh"
usb_prepare_step
# Cached media RPMs are already the deliverable; repacking them from payloads
# that the host did not ship would force a full guest compile.
((media_from_cache)) || usb_rpm_run bash "$ROOT/build/build-amd-mesa-rpm.sh"
((media_from_cache)) || usb_rpm_run bash "$ROOT/build/build-intel-mesa-rpm.sh"
usb_rpm_run bash "$ROOT/build/build-vm-mesa-rpm.sh"
((media_from_cache)) || usb_rpm_run bash "$ROOT/build/build-intel-media-rpm.sh"
((media_from_cache)) || usb_rpm_run bash "$ROOT/build/build-ffmpeg-rpm.sh"
usb_rpm_run bash "$ROOT/build/build-tms-kms-rpm.sh"
usb_prepare_step
cp "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-logos.rpm" "$STAGE/repo/packages/tmos-logos.rpm"
(cd "$STAGE/repo/packages" && sha256sum tmos-logos.rpm >tmos-logos.rpm.sha256)
for mesa_variant in amd intel vm; do
  cp "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-$mesa_variant-mesa.rpm" "$STAGE/repo/packages/tmos-$mesa_variant-mesa.rpm"
  (cd "$STAGE/repo/packages" && sha256sum "tmos-$mesa_variant-mesa.rpm" >"tmos-$mesa_variant-mesa.rpm.sha256")
done
cp "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-libva.rpm" "$STAGE/repo/packages/tmos-libva.rpm"
(cd "$STAGE/repo/packages" && sha256sum tmos-libva.rpm >tmos-libva.rpm.sha256)
cp "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-media.rpm" "$STAGE/repo/packages/tmos-intel-media.rpm"
(cd "$STAGE/repo/packages" && sha256sum tmos-intel-media.rpm >tmos-intel-media.rpm.sha256)
cp "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-ffmpeg.rpm" "$STAGE/repo/packages/tmos-ffmpeg.rpm"
(cd "$STAGE/repo/packages" && sha256sum tmos-ffmpeg.rpm >tmos-ffmpeg.rpm.sha256)
cp "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-tms-kms.rpm" "$STAGE/repo/packages/tmos-tms-kms.rpm"
(cd "$STAGE/repo/packages" && sha256sum tmos-tms-kms.rpm >tmos-tms-kms.rpm.sha256)
usb_prepare_step
# Embed the complete Fedora RPM set resolved for every supported install
# profile. The installer uses this signed snapshot without network access.
FEDORA_REPO="$STAGE/repo/fedora-rpms"
mkdir -p "$FEDORA_REPO"
cp -a "$FEDORA_PAYLOAD/rpms/." "$FEDORA_REPO/"
# TD desktop payload (compositor, shell, app servers, units). Built from the
# repository source in the guest so the binaries match the target release.
bash "$ROOT/build/build-td-payload.sh" "$STAGE/repo/install"
# Steam: ship the pinned official launcher and repack the 32-bit GL stack from
# the i686 download inputs. The bundle is built before createrepo so the GL
# RPMs can be dropped from the offline snapshot and can never be installed.
steam_dir="$STAGE/repo/install"
mkdir -p "$steam_dir"
launcher_src="${TMOS_DATA_ROOT:?}/work/TMOS/steam/steam-launcher.tar.gz"
[[ -s $launcher_src ]] || {
  printf 'build-usb: the Steam launcher archive is missing: %s\n' "$launcher_src" >&2
  exit 1
}
cp -f "$launcher_src" "$steam_dir/steam-launcher.tar.gz"
(cd "$steam_dir" && sha256sum steam-launcher.tar.gz >steam-launcher.tar.gz.sha256)
bash "$ROOT/build/build-steam32-gl.sh" "$FEDORA_REPO" "$steam_dir"
while IFS= read -r steam_src_rpm; do
  [[ -n $steam_src_rpm ]] || continue
  rm -f -- "$FEDORA_REPO/$steam_src_rpm"
done <"$steam_dir/steam32-gl.source-rpms"
group_args=()
[[ -s "$FEDORA_PAYLOAD/gnome-comps.xml" ]] && group_args=(--groupfile "$FEDORA_PAYLOAD/gnome-comps.xml")
createrepo_c --quiet "${group_args[@]}" "$FEDORA_REPO"
(cd "$FEDORA_REPO" && sha256sum -- *.rpm >SHA256SUMS)
# Xwayland resolves its runtime closure through the snapshot repository, so it
# must run after createrepo has written the metadata.
bash "$ROOT/build/build-steam-xwayland.sh" "$FEDORA_REPO" "$steam_dir"
createrepo_c --quiet "$STAGE/repo/packages"
printf 'Fedora %s RPM snapshot: %s packages\n' "${TMOS_FEDORA_RELEASE:-44}" \
  "$(find "$FEDORA_REPO" -maxdepth 1 -type f -name '*.rpm' | wc -l)"
usb_prepare_step
usb_prepare_step
# Stage the patched Plymouth script plugin so the installer can overwrite the
# installed system's crashing stock plugin before rebuilding its initramfs.
# The checksum published beside it lets the installer confirm integrity.
patched_plugin="$TMOS_WORK_ROOT/TMOS/plymouth-patched/script.so"
if [[ -s $patched_plugin && -s $patched_plugin.sha256 ]]; then
    (cd "$(dirname "$patched_plugin")" && sha256sum --check --status script.so.sha256) || {
        echo 'build-usb: patched Plymouth script plugin failed its checksum check.' >&2
        exit 1
    }
    mkdir -p "$STAGE/repo/install"
    install -m 0644 "$patched_plugin" "$STAGE/repo/install/plymouth-script.so"
    (cd "$STAGE/repo/install" && sha256sum plymouth-script.so >plymouth-script.so.sha256)
    echo 'build-usb: staged the patched Plymouth script plugin for the installer.'
else
    echo 'build-usb: patched Plymouth script plugin artifact is missing; run Build Plymouth script plugin first.' >&2
    exit 1
fi
usb_prepare_step
rm -f "$STAGE/images/LiveOS/rootfs.img"
node "$ROOT/build/check-pe-signatures.cjs" "$kernel"
cp "$kernel" "$STAGE/images/vmlinuz"
cp "$initramfs" "$STAGE/images/initramfs.img"
cp "$DIRECT_REPO_CONFIG" "$STAGE/repo/fedora-direct.repo"
cp -a "$PLYMOUTH_THEME" "$STAGE/repo/plymouth/tmos"
cp -a "$PLYMOUTH_SERVER_THEME" "$STAGE/repo/plymouth/tmos-server"
cp -a "$PLYMOUTH_BGRT_THEME" "$STAGE/repo/plymouth/tmos-bgrt"
cp -a "$PLYMOUTH_SERVER_BGRT_THEME" "$STAGE/repo/plymouth/tmos-server-bgrt"
cp -a "$ROOT/runtime/config/no-swap" "$STAGE/repo/no-swap"
cp -a "$ROOT/runtime/config/gpu-policy" "$STAGE/repo/gpu-policy"
cp -a "$ROOT/runtime/config/wifi-policy" "$STAGE/repo/wifi-policy"
cp -a "$ROOT/runtime/config/power-key" "$STAGE/repo/power-key"
cp -a "$ROOT/runtime/config/no-mdns" "$STAGE/repo/no-mdns"
cp -a "$TMOS_WORK_ROOT/TMOS/branding-root" "$STAGE/repo/branding"
cp -a "$ROOT/runtime/config/branding/." "$STAGE/repo/branding/"
chmod 0755 "$STAGE/repo/branding/usr/libexec/tmos-apply-branding"
mkdir -p "$STAGE/repo/install"
usb_prepare_step
first_boot_test_stage="$STAGE/repo/first-boot-test"
mkdir -p "$first_boot_test_stage/usr/libexec" "$first_boot_test_stage/usr/lib/systemd/system"
install -m 0755 "$ROOT/runtime/config/first-boot-test/usr/libexec/tmos-first-boot-test" \
    "$first_boot_test_stage/usr/libexec/tmos-first-boot-test"
install -m 0755 "$ROOT/runtime/config/first-boot-test/usr/libexec/tmos-remove-first-boot-test" \
    "$first_boot_test_stage/usr/libexec/tmos-remove-first-boot-test"
install -m 0644 "$ROOT/runtime/config/first-boot-test/usr/lib/systemd/system/tmos-first-boot-test.service" \
    "$first_boot_test_stage/usr/lib/systemd/system/tmos-first-boot-test.service"
install -m 0755 "$ROOT/runtime/config/first-boot-test/usr/libexec/tmos-first-boot-check" \
    "$first_boot_test_stage/usr/libexec/tmos-first-boot-check"
install -m 0755 "$ROOT/runtime/config/first-boot-test/usr/libexec/tmos-verify-desktop" \
    "$first_boot_test_stage/usr/libexec/tmos-verify-desktop"
install -m 0644 "$ROOT/runtime/config/first-boot-test/usr/lib/systemd/system/tmos-first-boot-check.service" \
    "$first_boot_test_stage/usr/lib/systemd/system/tmos-first-boot-check.service"
install -m 0644 "$ROOT/runtime/config/first-boot-test/usr/lib/systemd/system/tmos-first-boot-check.timer" \
    "$first_boot_test_stage/usr/lib/systemd/system/tmos-first-boot-check.timer"
(cd "$first_boot_test_stage" && sha256sum \
    usr/libexec/tmos-first-boot-test \
    usr/libexec/tmos-remove-first-boot-test \
    usr/libexec/tmos-first-boot-check \
    usr/lib/systemd/system/tmos-first-boot-test.service \
    usr/lib/systemd/system/tmos-first-boot-check.service \
    usr/lib/systemd/system/tmos-first-boot-check.timer >SHA256SUMS)
# M8 TD desktop: the installer needs the replacement script, its package list
# and the removal verifier on the media next to the legacy GNOME script.
install -m 0755 "$ROOT/runtime/config/install/desktop.sh" \
    "$STAGE/repo/install/desktop.sh"
install -m 0644 "$ROOT/config/packages/desktop-profile.txt" \
    "$STAGE/repo/install/desktop-profile.txt"
install -m 0755 "$ROOT/runtime/config/first-boot-test/usr/libexec/tmos-verify-desktop" \
    "$STAGE/repo/install/tmos-verify-desktop"
install -m 0755 "$ROOT/build/prune-firmware.sh" "$STAGE/repo/install/prune-firmware.sh"
install -m 0755 "$ROOT/build/prune-wireless-modules.sh" "$STAGE/repo/install/prune-wireless-modules.sh"
[[ -s "$ROOT/ICON/icons.tar.xz" ]] || {
    printf 'build-usb: bundled Steam icons are missing: %s\n' "$ROOT/ICON/icons.tar.xz" >&2
    exit 1
}
usb_prepare_step
# Check the official stable release during image builds, then refresh the TMS
# archive so its current fixes and scrcpy runtime are included in the image.
SCRCPY_SOURCE="$TMOS_APP_WORK_ROOT/TMS/scrcpy"
mkdir -p "$(dirname -- "$SCRCPY_SOURCE")"
node "$ROOT/App/TMS/scripts/update-scrcpy-for-image.mjs"
for tool in adb scrcpy scrcpy-server; do
    [[ -s "$SCRCPY_SOURCE/$tool" ]] || {
        printf 'build-usb: latest scrcpy bundle is missing %s.\n' "$tool" >&2
        exit 1
    }
done
mkdir -p "$STAGE/repo/system-tools/scrcpy"
cp -a "$SCRCPY_SOURCE/." "$STAGE/repo/system-tools/scrcpy/"
TMS_VERSION=$(<"$ROOT/App/TMS/APP_VERSION")
TMS_BUNDLE="$TMOS_APP_OUTPUT_ROOT/TMS/tms-$TMS_VERSION"
if [[ ! -d $TMS_BUNDLE ]]; then
  printf 'build-usb: no packed TMS bundle is available; building TMS before refreshing it.\n'
  bash "$ROOT/App/TMS/build.sh"
fi
bash "$ROOT/App/TMS/update.sh"
# C stager (no Node.js): copies the packed app archives and writes the
# installed-apps/app-versions manifests.
cc -std=c17 -O2 -Wall -Wextra -Werror "$ROOT/build/tmos-app-stage.c" \
  -o "$ROOT/build/tmos-app-stage"
TMOS_DATA_ROOT="$TMOS_DATA_ROOT" "$ROOT/build/tmos-app-stage" \
  "$ROOT/App" "$STAGE/repo/apps"
# TD apps render their bundled web UI through libtd-web; drop the retired
# node/TMA launchers from the media archives and point desktop entries at
# td-web-view before the installer ever sees them.
for archive in "$STAGE/repo/apps"/*.tar.gz; do
  [[ -s $archive ]] || continue
  repack=$(mktemp -d "$TMOS_WORK_ROOT/TMOS/app-pack.XXXXXX")
  tar -xzf "$archive" -C "$repack"
  find "$repack" -type f \( -name 'run-*.sh' -o -name managed_app_lifecycle.sh \
       -o -name app_server_systemd.sh \) -delete
  for desk in "$repack"/*/*.desktop; do
    [[ -f $desk ]] || continue
    app_id=$(basename "$(dirname "$desk")")
    app_id=${app_id%%-*}
    page=
    for candidate in web/index.html public/index.html index.html; do
      if [[ -f "$(dirname "$desk")/$candidate" ]]; then
        page="/opt/tmos/apps/$app_id/$candidate"
        break
      fi
    done
    [[ -n $page ]] || continue
    sed -i "s|^Exec=.*|Exec=td-web-view --run --title ${app_id^^} $page|" "$desk"
  done
  tar -czf "$archive" -C "$repack" .
  rm -rf "$repack"
done
# App icons for the Overview: render the bundled SVG favicons to the tiny PPM
# format td-image can rasterise without an image library.
mkdir -p "$STAGE/repo/icons"
for app_id in tmc tmf tml tms tmt tmv; do
  app_dir="$ROOT/App/${app_id^^}"
  icon_svg=
  for candidate in "$app_dir/favicon.svg" "$app_dir/public/favicon.svg" "$app_dir/web/favicon.svg"; do
    [[ -f $candidate ]] && { icon_svg=$candidate; break; }
  done
  [[ -n $icon_svg ]] || continue
  rsvg-convert -w 96 -h 96 -o "$STAGE/repo/icons/$app_id.ppm" "$icon_svg"
done
node "$ROOT/build/stage-server-apps.cjs" "$ROOT/Server App" "$STAGE/repo/server-apps"
usb_prepare_step
# M8: the TD desktop overlay (vendored Kanit + fontconfig rules).
cp -a "$ROOT/runtime/config/desktop" "$STAGE/repo/desktop"
# Live media boot entry: quiet Plymouth-first boot, no network before the
# installer, NVIDIA modules blacklisted so only AMD/Intel/virtio GPU stacks load.
kernel_console=${TMOS_KERNEL_CONSOLE:-console=tty0 console=ttyS0,115200n8}
cat >"$STAGE/boot/grub/grub.cfg" <<GRUBCFG
search --no-floppy --file --set=root /images/vmlinuz
set default=0
set timeout=0
set timeout_style=hidden
menuentry 'TMOS' {
    linux /images/vmlinuz ${kernel_console} rhgb quiet rd.quiet loglevel=0 rd.udev.log_level=3 rd.systemd.show_status=0 systemd.show_status=0 rd.neednet=0 rd.plymouth=1 plymouth.enable=1 selinux=0 systemd.unit=multi-user.target rd.driver.blacklist=nouveau,nvidia,nvidia_drm,nvidia_modeset,nvidia_uvm modprobe.blacklist=nouveau,nvidia,nvidia_drm,nvidia_modeset,nvidia_uvm
    initrd /images/initramfs.img
    boot
}
GRUBCFG

# Put the complete boot menu next to both signed EFI loaders. The old two-hop
# config searched a volume label, then chained to /boot/grub/grub.cfg; when
# either lookup failed Fedora's signed GRUB dropped to its `grub>` prompt.
rm -rf "$STAGE/EFI"
cp -a "$SIGNED_EFI" "$STAGE/EFI"
cp "$STAGE/boot/grub/grub.cfg" "$STAGE/EFI/fedora/grub.cfg"
cp "$STAGE/boot/grub/grub.cfg" "$STAGE/EFI/BOOT/grub.cfg"
usb_prepare_step
# Preserve Unix permissions/symlinks inside SquashFS; the physical USB has
# exactly one FAT32 ESP containing the signed boot chain and installer image.
USB_OUT="$TMOS_TMOS_OUTPUT_ROOT/usb"
MEDIA_STAGE="$USB_OUT/media-root"
FAT_STAGE="$USB_OUT/stage"
TOOLS="$TMOS_TOOLS_ROOT/squashfs-tools/root"
SQUASHFS_LD_LIBRARY_PATH="$TOOLS/usr/lib64:$TOOLS/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
MKSQUASHFS=$(command -v mksquashfs || true)
MKSQUASHFS=${MKSQUASHFS:-$TOOLS/usr/bin/mksquashfs}
[[ -x $MKSQUASHFS ]] || { echo 'build-usb: mksquashfs is missing.' >&2; exit 1; }
rm -rf "$MEDIA_STAGE" "$FAT_STAGE"
mkdir -p "$MEDIA_STAGE/images/LiveOS" "$FAT_STAGE/images"
cp -al "$STAGE/repo" "$MEDIA_STAGE/repo"
steam_archive="$MEDIA_STAGE/repo/install/steam-launcher.tar.gz"
[[ -s "$steam_archive" ]] || steam_archive=""
node "$ROOT/build/write-offline-rpm-manifest.cjs" \
  "$MEDIA_STAGE/repo/fedora-rpms" "$MEDIA_STAGE/repo/package-snapshot.json" \
  "${TMOS_FEDORA_RELEASE:-44}" "$(rpm -E '%{fedora}')" $steam_archive
cp -al "$STAGE/images/LiveOS/rootfs.squashfs" "$MEDIA_STAGE/images/LiveOS/rootfs.squashfs"
cp -a "$STAGE/EFI" "$STAGE/boot" "$FAT_STAGE/"
cp "$STAGE/images/vmlinuz" "$STAGE/images/initramfs.img" "$FAT_STAGE/images/"
usb_prepare_step
# mksquashfs emits one -info record for each archived inode. Count the same
# staged tree up front so the UI can show compression progress while the
# command runs, instead of jumping from the last completed phase to 100%.
squashfs_items=$(find "$MEDIA_STAGE" -mindepth 0 -printf . | wc -c)
[[ $squashfs_items =~ ^[1-9][0-9]*$ ]] || {
  printf 'build-usb: could not count SquashFS input entries (%s).\n' "$squashfs_items" >&2
  exit 1
}
usb_prepare_step
  LD_LIBRARY_PATH="$SQUASHFS_LD_LIBRARY_PATH" \
  TMOS_CLI_PROGRESS_TOTAL="$squashfs_items" \
      tma_tool_progress usb-compress 'Compress installer media' squashfs-info files \
      "$MKSQUASHFS" "$MEDIA_STAGE" "$FAT_STAGE/media.squashfs" -noappend -all-root \
      -comp zstd -Xcompression-level 3 -b 1M -processors "${TT_SQUASHFS_CPUS:-4}" -info -progress
tma_tool_progress usb-image 'Write USB partition and files' items bytes \
    node "$ROOT/build/usb-image.cjs" create "$FAT_STAGE" "$IMAGE"
# The final checksum over the multi-GB image is the last long-running step in
# this stage and has no self-reported progress, so the UI previously froze at
# 99% until it finished. Stream it through the progress-aware helper, which
# emits "TMOS_CLI_PROGRESS read/total" bytes and writes the same
# "<hex>  <basename>" checksum file the standalone sha256sum produced.
tma_tool_progress usb-checksum 'Checksum USB image' items bytes \
    node "$ROOT/build/sha256-progress.cjs" "$IMAGE" "$IMAGE.sha256"
