#!/usr/bin/env bash
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT"
source "$ROOT/config/release.conf"
source "$ROOT/App/TMA/scripts/tma_ui.sh"
source "$ROOT/build/build-lock.sh"
source "$ROOT/build/select-build-versions.sh"
# The host controller only needs administrator rights when installing the
# optional QEMU utility set. The Fedora guest also needs sudo for dracut and
# initramfs ownership; its provisioned NOPASSWD rule is scoped to that VM.
if [[ ${TMOS_BUILD_GUEST:-0} == 1 ]]; then
  export TMOS_CLI_SUDO_POLICY=required
else
  export TMOS_CLI_SUDO_POLICY=none
fi

usage() {
  cat <<'USAGE'
Usage: ./build.sh [--fedora VERSION] [--mesa VERSION] [--ffmpeg VERSION]
                  [--libva VERSION] [--gmmlib VERSION] [--mirror ID]
                  [--non-interactive]
                  [--vm-cpus N] [--vm-memory GiB] [--vm-disk GiB]

  Selects and locks Fedora/Mesa/FFmpeg/libva/GmmLib releases, then builds installer RPM payloads,
  AMD and Intel graphics stacks, initramfs, live root,
  and USB image, then verifies it. TMS is refreshed and the official stable
  scrcpy release is checked when assembling the USB image; other app archives
  are reused.
  --mirror chooses the single Fedora server used for every download, the guest
  repositories, and RPM resolution, by preset id from config/mirrors.json
  (official, huawei, or freedif). Presets are the only mirror option.
  FFmpeg is built fresh in every round; its source is checked out under
  TMOS-data/cache/ffmpeg and the runtime is packaged as tmos-ffmpeg.rpm in the
  image alongside the project AMD Mesa RPM. No build cache is carried between
  rounds, so the guest output always reflects the selected versions.
  Build output and events are kept under TMOS-data/log/TMOS/build/.
USAGE
}

selector_args=()
while (($#)); do
  case $1 in
    --vm-cpus|--vm-memory|--vm-disk)
      (($# >= 2)) || { printf 'build.sh: %s requires a value.\n' "$1" >&2; exit 2; }
      case $1 in
        --vm-cpus) export TMOS_VM_CPUS=$2 ;;
        --vm-memory) export TMOS_VM_MEMORY_GIB=$2 ;;
        --vm-disk) export TMOS_VM_DISK_GIB=$2 ;;
      esac
      shift 2
      ;;
    --vm-cpus=*|--vm-memory=*|--vm-disk=*)
      key=${1%%=*}; value=${1#*=}
      case $key in
        --vm-cpus) export TMOS_VM_CPUS=$value ;;
        --vm-memory) export TMOS_VM_MEMORY_GIB=$value ;;
        --vm-disk) export TMOS_VM_DISK_GIB=$value ;;
      esac
      shift
      ;;
    *) selector_args+=("$1"); shift ;;
  esac
done

for arg in "${selector_args[@]}"; do
  if [[ $arg == -h || $arg == --help ]]; then
    tmos_select_build_versions "${selector_args[@]}"
  fi
done
tmos_acquire_image_build_lock
tmos_select_build_versions "${selector_args[@]}"
BASE_FEDORA_RELEASE=$TMOS_FEDORA_RELEASE
export BASE_FEDORA_RELEASE

# Mirror lock: the build must use exactly one of the three shipped presets
# from config/mirrors.json (official / huawei / freedif).  The selector writes
# the chosen preset into the manifest; reject anything else (or a preset file
# that lost one of the three) before the QEMU build VM is created.
locked_mirror=$(node -e 'const m=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8"));process.stdout.write(String(m.buildMirror||""));' "$TMOS_BUILD_MANIFEST")
case "$locked_mirror" in
  official|huawei|freedif) ;;
  *)
    printf 'build: manifest buildMirror "%s" is not one of the locked presets (official, huawei, freedif).\n' "$locked_mirror" >&2
    exit 2
    ;;
esac
for preset in official huawei freedif; do
  tmos_mirror_preset "$preset" >/dev/null || {
    printf 'build: config/mirrors.json is missing the locked preset "%s".\n' "$preset" >&2
    exit 2
  }
done
printf 'build: mirror lock = %s (official, huawei, freedif)\n' "$locked_mirror" >&2

# The developer host only selects versions and drives a Fedora Cloud build VM.
# The same entry point runs the unchanged pipeline when the guest flag is set.
if [[ ${TMOS_BUILD_GUEST:-0} != 1 ]]; then
  # Prompt for sudo upfront on the user's live terminal before the TUI opens
  # so Step 1/21 (Update all TMOS apps, including TMF) runs non-interactively.
  # Only ask for sudo when it is actually needed: installing the QEMU tools
  # or when /dev/kvm is not accessible to this user. With the tools installed
  # and KVM available the whole host pipeline runs unprivileged (the guest has
  # its own scoped NOPASSWD rule).
  if command -v sudo >/dev/null 2>&1; then
    if ! command -v qemu-system-x86_64 >/dev/null 2>&1 ||
       ! command -v qemu-img >/dev/null 2>&1 ||
       [[ ! -r /dev/kvm ]]; then
      sudo -v || { printf 'build: sudo authentication failed.\n' >&2; exit 1; }
    fi
  fi
  # The host needs a QEMU system emulator to drive the build VM, so check for
  # it here before the pipeline starts. Install qemu-system-x86 when the
  # emulator is absent; the pipeline also uses qemu-img to create the build VM
  # overlay, so install it additionally when it is absent. run-qemu-build.sh
  # re-verifies the complete host tool set in its first stage.
  declare -A qemu_package_for_tool=([qemu-system-x86_64]=qemu-system-x86 [qemu-img]=qemu-img)
  missing_qemu_tools=()
  for qemu_tool in qemu-system-x86_64 qemu-img; do
    command -v "$qemu_tool" >/dev/null 2>&1 || missing_qemu_tools+=("$qemu_tool")
  done
  if ((${#missing_qemu_tools[@]})); then
    missing_qemu_packages=()
    for qemu_tool in "${missing_qemu_tools[@]}"; do
      missing_qemu_packages+=("${qemu_package_for_tool[$qemu_tool]}")
    done
    printf 'Missing QEMU host tools (%s); installing %s with DNF.\n' \
      "${missing_qemu_tools[*]}" "${missing_qemu_packages[*]}" >&2
    if ((EUID == 0)); then
      dnf install -y "${missing_qemu_packages[@]}"
    elif command -v sudo >/dev/null && sudo -n true 2>/dev/null; then
      sudo dnf install -y "${missing_qemu_packages[@]}"
    else
      command -v gnome-terminal >/dev/null 2>&1 || {
        printf 'build: missing QEMU host tools (%s); install %s with DNF and retry.\n' \
          "${missing_qemu_tools[*]}" "${missing_qemu_packages[*]}" >&2
        exit 1
      }
      gnome-terminal --wait --title='TMOS QEMU host tools' -- bash -lc \
        "sudo dnf install -y ${missing_qemu_packages[*]}; status=\$?; printf '\\nQEMU host tool installation exit: %s\\n' \"\$status\"; read -r -p 'Press Enter to close this terminal...' _; exit \"\$status\"" \
        || exit 1
    fi
    for qemu_tool in "${missing_qemu_tools[@]}"; do
      command -v "$qemu_tool" >/dev/null 2>&1 || {
        printf 'build: %s is still missing after installing %s.\n' "$qemu_tool" "${missing_qemu_packages[*]}" >&2
        exit 1
      }
    done
    printf 'QEMU host tools installed: %s\n' "${missing_qemu_tools[*]}"
  fi
  # Step the displayed percentage toward each real value instead of jumping
  # by a whole sub-phase weight (the guest reports real milestones; this only
  # smooths the presentation).
  export TMOS_CLI_SMOOTH_PROGRESS=1
  # Wrap the host QEMU controller in the tmos-cli box (with-cli-box.sh /
  # tmos-cli run) so the Cloud image download and all 20 stages show a live
  # percentage. Version selection already finished above in the raw terminal;
  # a non-TTY/too-small terminal falls back to plain mode with full logging.
  exec bash "$ROOT/build/with-cli-box.sh" --title 'TMOS Fedora QEMU build' --root "$ROOT" --sudo none -- bash "$ROOT/build/run-qemu-build.sh" --manifest "$TMOS_BUILD_MANIFEST"
fi

tma_ui_bootstrap 'TMOS IMAGE BUILD' "$ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS IMAGE BUILD'

step=0
stage_ids=(tmos-1 tmos-2 tmos-3 tmos-4 tmos-5 tmos-6 tmos-7 tmos-8 tmos-9 tmos-10 tmos-11 tmos-12 tmos-13 tmos-14)
stage_labels=(
  'Build environment preflight'
  'Run pre-build checks'
  'Build DRM libva'
  'Intel VA drivers'
  'FFmpeg dependencies'
  'AMD Mesa'
  'Intel Mesa'
  'Resolve installer RPMs'
  'RPM checksums'
  'Build Plymouth script plugin'
  'Build initramfs'
  'Compress live root'
  'Assemble USB image'
  'Verify USB image'
)
for index in "${!stage_ids[@]}"; do
  tma_plan_register "${stage_ids[index]}" "$((index + 1))/14 ${stage_labels[index]}"
done
tma_plan_lock
run_step() {
  step=$((step + 1))
  local id=${stage_ids[step-1]} label="$step/14 $1" status
  # Key guest phase/progress relay records by this step (tmos-N); child build
  # scripts reset TMOS_CLI_CURRENT_STAGE to their own scope ids.
  export TMOS_GUEST_STEP=$id
  if [[ ${TMOS_BUILD_GUEST:-0} == 1 && -n ${TMOS_GUEST_PROGRESS_FILE:-} ]]; then
    printf '%s\tRUN\t%s\n' "$id" "$label" >>"$TMOS_GUEST_PROGRESS_FILE"
  fi
  tma_plan_start "$id" "$label"
  shift
  if tma_tool "$@"; then
    tma_plan_done "$id"
    if [[ ${TMOS_BUILD_GUEST:-0} == 1 && -n ${TMOS_GUEST_PROGRESS_FILE:-} ]]; then
      printf '%s\tDONE\t%s\n' "$id" "$label" >>"$TMOS_GUEST_PROGRESS_FILE"
    fi
  else
    status=$?
    tma_stage_fail "$id" "exit $status" ''
    if [[ ${TMOS_BUILD_GUEST:-0} == 1 && -n ${TMOS_GUEST_PROGRESS_FILE:-} ]]; then
      printf '%s\tFAIL\texit %s\n' "$id" "$status" >>"$TMOS_GUEST_PROGRESS_FILE"
    fi
    return "$status"
  fi
}

run_step 'Build environment preflight' bash "$ROOT/build/check-host.sh"
if [[ ${TMOS_SKIP_PREFLIGHT:-0} == 1 ]]; then
  echo 'build: pre-build checks skipped (TMOS_SKIP_PREFLIGHT=1)'
else
  run_step 'Run pre-build checks' bash "$ROOT/build/preflight-tests.sh"
fi
media_pkgs="$TMOS_TMOS_OUTPUT_ROOT/packages"
media_cached=0
if [[ ${TMOS_MEDIA_FROM_CACHE:-0} == 1 && \
      -s "$media_pkgs/tmos-libva.rpm" && -s "$media_pkgs/tmos-amd-mesa.rpm" && \
      -s "$media_pkgs/tmos-intel-mesa.rpm" && -s "$media_pkgs/tmos-intel-media.rpm" && \
      -s "$media_pkgs/tmos-ffmpeg.rpm" ]]; then
  media_cached=1
  echo 'build: using the locked host media cache (skipping media compiles)'
  export TMOS_LIBVA_READY=1
  ffmpeg_sdk="$TMOS_DATA_ROOT/sdk/fedora-$TMOS_FEDORA_RELEASE/ffmpeg/$TMOS_FFMPEG_TAG"
  if [[ -s "$media_pkgs/tmos-ffmpeg-sdk.tar.zst" && ! -s "$ffmpeg_sdk/VERSION" ]]; then
    mkdir -p "$ffmpeg_sdk"
    tar --zstd -xf "$media_pkgs/tmos-ffmpeg-sdk.tar.zst" -C "$ffmpeg_sdk"
    echo 'build: staged the cached FFmpeg SDK for the KMS media broker'
  fi
fi
if ((media_cached == 0)); then
  run_step 'Build DRM libva' bash "$ROOT/build/build-libva.sh"
  source "$ROOT/build/libva-sdk-env.sh"
  tmos_prepare_libva_sdk
  export TMOS_LIBVA_READY=1
  run_step 'Intel VA drivers' bash "$ROOT/build/build-intel-media-stack.sh"
  run_step 'FFmpeg dependencies' bash "$ROOT/install-dep-ffmpeg.sh"
  run_step 'AMD Mesa' bash "$ROOT/build/build-amd-mesa.sh"
  run_step 'Intel Mesa' bash "$ROOT/build/build-intel-mesa.sh"
else
  # Cached RPMs replace steps 3-7. Advance the index and close those stages so
  # every later label still matches the step actually running.
  for _media_skip in libva intel-media ffmpeg amd-mesa intel-mesa; do
    step=$((step + 1))
    id=${stage_ids[step-1]}
    label="$step/14 ${stage_labels[step-1]} (host cache)"
    tma_plan_start "$id" "$label" || true
    tma_plan_done "$id" || true
    if [[ ${TMOS_BUILD_GUEST:-0} == 1 && -n ${TMOS_GUEST_PROGRESS_FILE:-} ]]; then
      printf '%s\tDONE\t%s\n' "$id" "$label" >>"$TMOS_GUEST_PROGRESS_FILE"
    fi
  done
fi
run_step 'Resolve installer RPMs' bash "$ROOT/build/resolve-packages.sh"
run_step 'RPM checksums' bash "$ROOT/build/collect-rpms.sh"
run_step 'Build Plymouth script plugin' bash "$ROOT/build/build-plymouth-script-plugin.sh"
run_step 'Build initramfs' bash "$ROOT/build/build-initramfs.sh"
run_step 'Compress live root' bash "$ROOT/build/build-live-root.sh"
run_step 'Assemble USB image' bash "$ROOT/build/build-usb.sh"
run_step 'Verify USB image' bash "$ROOT/build/verify-usb.sh"
node "$ROOT/build/audit-chromium-shells.cjs" verify "$TMOS_BUILD_MANIFEST" "$TMOS_APP_OUTPUT_ROOT"

image_path=${USB_IMAGE_OUTPUT:-$TMOS_TMOS_OUTPUT_ROOT/usb/tmos-$DISTRO_VERSION-x86_64.img}
# QEMU/debug test images are transient artifacts. Keep the release image and
# its checksum as the only image pair in the USB output directory.
for stale_image in "$TMOS_TMOS_OUTPUT_ROOT"/usb/tmos-qemu-install-*.img; do
  [[ -f $stale_image && $stale_image != "$image_path" ]] || continue
  rm -f -- "$stale_image" "$stale_image.sha256"
done
tma_artifact "$image_path"

# Only a fully verified build becomes the default selection for the next run.
manifest_success="$TMOS_TMOS_OUTPUT_ROOT/build-manifest.json"
manifest_tmp="$manifest_success.tmp"
if ((media_cached)); then
  # The host cache supplies RPMs, not the intermediate payload trees, so the
  # success manifest records the cache instead of per-payload fingerprints.
  node -e 'const fs=require("fs");const p=process.argv[1],o=JSON.parse(fs.readFileSync(p,"utf8"));o.status="success";o.image=process.argv[2];o.imageSha256=fs.readFileSync(process.argv[2]+".sha256","utf8").trim().split(/\s+/)[0];o.dependencyFingerprints={media:"host-cache"};for(const target of [process.argv[3],process.argv[4]])fs.writeFileSync(target,JSON.stringify(o,null,2)+"\n")' \
    "$TMOS_BUILD_MANIFEST" "$image_path" "$manifest_tmp" "$TMOS_BUILD_MANIFEST"
else
  node -e 'const fs=require("fs");const p=process.argv[1],o=JSON.parse(fs.readFileSync(p,"utf8")),readJson=x=>JSON.parse(fs.readFileSync(x,"utf8"));o.status="success";o.image=process.argv[2];o.imageSha256=fs.readFileSync(process.argv[2]+".sha256","utf8").trim().split(/\s+/)[0];o.dependencyFingerprints={ffmpeg:fs.readFileSync(process.argv[4]+"/usr/share/tmos/ffmpeg-build-fingerprint.sha256","utf8").trim(),libva:readJson(process.argv[5]+"/usr/share/tmos/libva-build-manifest.json").fingerprint,mesaAMD:readJson(process.argv[6]+"/share/tmos/mesa-build-manifest.json").fingerprint,mesaIntel:readJson(process.argv[7]+"/share/tmos/mesa-build-manifest.json").fingerprint,intelMedia:readJson(process.argv[9]+"/usr/share/tmos/intel-media-build-manifest.json")};for(const target of [process.argv[3],process.argv[8]])fs.writeFileSync(target,JSON.stringify(o,null,2)+"\n")' \
    "$TMOS_BUILD_MANIFEST" "$image_path" "$manifest_tmp" \
    "$TMOS_FFMPEG_PAYLOAD_ROOT" "$TMOS_WORK_ROOT/TMOS/fedora-$TMOS_FEDORA_RELEASE/libva/$TMOS_LIBVA_VERSION/payload" \
    "$ROOT/gpu-amd/mesa" "$ROOT/gpu-intel/mesa" "$TMOS_BUILD_MANIFEST" \
    "$TMOS_WORK_ROOT/TMOS/fedora-$TMOS_FEDORA_RELEASE/intel-media/${TMOS_INTEL_MEDIA_TAG}-${TMOS_GMMLIB_TAG}/libva-$TMOS_LIBVA_VERSION/payload"
fi
mv -f -- "$manifest_tmp" "$manifest_success"
