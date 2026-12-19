#!/usr/bin/env bash
set -Eeuo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMB/scripts/tma_ui.sh"
: "${TMOS_CLI_SUDO_POLICY:=required}"; export TMOS_CLI_SUDO_POLICY
tma_ui_bootstrap 'TMOS AMD MESA BUILD' "$ROOT" "$TMOS_LOG_ROOT/TMOS/mesa-build/output.log" "$0" "$@"
tma_ui_begin 'TMOS AMD MESA BUILD'
tma_plan_singleton "action-${BASHPID}-amd-mesa" 'TMOS AMD MESA BUILD'

# Declare this action's complete progress plan before dependencies or network
# work begin. Otherwise its single completed dependency child looks like 100%
# of all known work while Mesa is still cloning/configuring/compiling.
MESA_PROGRESS_STAGE=${TMOS_CLI_ACTION_STAGE:-}
MESA_PHASE_PREFIX="mesa-${BASHPID}"
MESA_PHASE_CLONE="$MESA_PHASE_PREFIX-clone"
MESA_PHASE_FETCH="$MESA_PHASE_PREFIX-fetch"
MESA_PHASE_CHECKOUT="$MESA_PHASE_PREFIX-checkout"
MESA_PHASE_VALIDATE="$MESA_PHASE_PREFIX-validate"
MESA_PHASE_CONFIGURE="$MESA_PHASE_PREFIX-configure"
MESA_PHASE_BUILD="$MESA_PHASE_PREFIX-build"
MESA_PHASE_INSTALL="$MESA_PHASE_PREFIX-install"
MESA_PHASE_PROMOTE="$MESA_PHASE_PREFIX-promote"
if [[ -n $MESA_PROGRESS_STAGE ]]; then
  tma_progress_phase "$MESA_PROGRESS_STAGE" "$MESA_PHASE_CLONE" 'Clone Mesa source' 3
  tma_progress_phase "$MESA_PROGRESS_STAGE" "$MESA_PHASE_FETCH" 'Fetch Mesa release tag' 3
  tma_progress_phase "$MESA_PROGRESS_STAGE" "$MESA_PHASE_CHECKOUT" 'Checkout Mesa release' 1
  tma_progress_phase "$MESA_PROGRESS_STAGE" "$MESA_PHASE_VALIDATE" 'Validate Mesa source and options' 1
  tma_progress_phase "$MESA_PROGRESS_STAGE" "$MESA_PHASE_CONFIGURE" 'Configure AMD Mesa' 1
  tma_progress_phase "$MESA_PROGRESS_STAGE" "$MESA_PHASE_BUILD" 'Compile AMD Mesa' 12
  tma_progress_phase "$MESA_PROGRESS_STAGE" "$MESA_PHASE_INSTALL" 'Install Mesa to staging' 1
  tma_progress_phase "$MESA_PROGRESS_STAGE" "$MESA_PHASE_PROMOTE" 'Verify and promote Mesa payload' 1
fi

mesa_phase_complete() {
  local phase_id=$1 source=${2:-completed}
  [[ -n $MESA_PROGRESS_STAGE ]] || return 0
  tma_progress_update "$MESA_PROGRESS_STAGE" "$phase_id" 1 1 items "$source"
}

# Retry transient upstream errors without hiding command output or treating
# cancellation as a retryable failure. Clone attempts use a disposable path,
# so a partial checkout can be removed safely before trying again.
mesa_retry_progress() {
  local phase_id=$1 label=$2 parser=$3 unit=$4 retry_label=$5 cleanup_path=$6
  shift 6
  local attempt status delay
  for attempt in 1 2 3; do
    [[ -z $cleanup_path ]] || rm -rf -- "$cleanup_path"
    if tma_tool_progress "$phase_id" "$label" "$parser" "$unit" "$@"; then
      return 0
    else
      status=$?
    fi
    case $status in 129|130|131|143) return "$status" ;; esac
    ((attempt < 3)) || return "$status"
    delay=$((attempt * 5))
    printf '%s failed (attempt %d/3, exit %d); retrying in %ds\n' \
      "$retry_label" "$attempt" "$status" "$delay" >&2
    sleep "$delay" || return $?
  done
  return 1
}

if (($#)); then
  printf 'Usage: build/build-amd-mesa.sh\n' >&2
  exit 2
fi
[[ $(rpm -E '%{fedora}') == ${TMOS_FEDORA_RELEASE:-44} && $(rpm -E '%{_arch}') == x86_64 ]] || {
  printf 'build-amd-mesa: Fedora %s x86_64 build host is required (cross-release target-root integration is not complete).\n' \
    "${TMOS_FEDORA_RELEASE:-44}" >&2; exit 1;
}

TAG=${TMOS_MESA_RESOLVED_TAG:-$(bash "$ROOT/build/resolve-mesa-version.sh")}
[[ $TAG =~ ^mesa-[0-9]+[.][0-9]+[.][0-9]+$ ]] || { printf 'build-amd-mesa: invalid stable tag: %s\n' "$TAG" >&2; exit 1; }
VERSION=${TAG#mesa-}
MESA_GIT_URL=${TMOS_MESA_GIT_URL:-https://gitlab.freedesktop.org/mesa/mesa.git}
SOURCE_ROOT="$TMOS_CACHE_ROOT/mesa/fedora-${TMOS_FEDORA_RELEASE:-44}"
SOURCE="$SOURCE_ROOT/$TAG"
WORK="$TMOS_WORK_ROOT/mesa/fedora-${TMOS_FEDORA_RELEASE:-44}/$TAG"
BUILD="$WORK/build"
STAGE="$WORK/stage"
PAYLOAD="$ROOT/gpu-amd/mesa"
LOCK="$TMOS_WORK_ROOT/mesa/.install.lock"
mkdir -p "$SOURCE_ROOT" "$WORK" "$(dirname -- "$LOCK")" "$ROOT/gpu-amd"
exec 9>"$LOCK"
flock -n 9 || { printf 'build-amd-mesa: another Mesa build/promotion is active.\n' >&2; exit 1; }

bash "$ROOT/build/install-dep-mesa.sh"

LIBVA_SDK="$TMOS_DATA_ROOT/sdk/fedora-${TMOS_FEDORA_RELEASE:-44}/libva/${TMOS_LIBVA_VERSION:-2.23.0}"
if [[ ! -s "$LIBVA_SDK/usr/lib64/pkgconfig/libva.pc" ]]; then
  bash "$ROOT/build/build-libva.sh"
fi
source "$ROOT/build/libva-sdk-env.sh"
tmos_prepare_libva_sdk

if [[ ! -d $SOURCE/.git ]]; then
  temp_source="$SOURCE_ROOT/.${TAG}.clone-${BASHPID}"
  mesa_retry_progress "$MESA_PHASE_CLONE" 'Clone Mesa source' git percent \
    'Mesa source clone' "$temp_source" \
    timeout 600 git -c http.version=HTTP/1.1 clone --config http.version=HTTP/1.1 \
      --progress --depth 1 --single-branch --branch "$TAG" --no-checkout \
      "$MESA_GIT_URL" "$temp_source"
  mesa_retry_progress "$MESA_PHASE_FETCH" 'Fetch Mesa release tag' git percent \
    'Mesa release tag fetch' '' \
    timeout 300 git -c http.version=HTTP/1.1 -C "$temp_source" fetch --progress --depth 1 origin "refs/tags/$TAG"
  tma_tool_progress "$MESA_PHASE_CHECKOUT" 'Checkout Mesa release' none items \
    git -C "$temp_source" checkout --detach FETCH_HEAD
  git -C "$temp_source" tag --force "$TAG" FETCH_HEAD
  mv -- "$temp_source" "$SOURCE"
else
  # Existing partial-clone caches can still lazy-fetch objects. Keep their
  # source intact, but apply the same transport setting to those fetches.
  git -C "$SOURCE" config http.version HTTP/1.1
  mesa_phase_complete "$MESA_PHASE_CLONE" cached
  mesa_phase_complete "$MESA_PHASE_FETCH" cached
  mesa_phase_complete "$MESA_PHASE_CHECKOUT" cached
fi
[[ $(git -C "$SOURCE" describe --tags --exact-match HEAD 2>/dev/null || true) == "$TAG" ]] || {
  printf 'build-amd-mesa: cached source does not match %s: %s\n' "$TAG" "$SOURCE" >&2; exit 1;
}
[[ -z $(git -C "$SOURCE" status --porcelain) ]] || {
  printf 'build-amd-mesa: source checkout has local changes; preserving it and stopping: %s\n' "$SOURCE" >&2; exit 1;
}
COMMIT=$(git -C "$SOURCE" rev-parse HEAD)
if [[ -n ${TMOS_MESA_COMMIT:-} && $COMMIT != "$TMOS_MESA_COMMIT" ]]; then
  printf 'build-amd-mesa: source commit differs from the build selection manifest.\n' >&2; exit 1
fi
OPTIONS="$SOURCE/meson.options"
[[ -s $OPTIONS ]] || OPTIONS="$SOURCE/meson_options.txt"
[[ -s $OPTIONS ]] || { printf 'build-amd-mesa: release has no Meson options file.\n' >&2; exit 1; }
mesa_has_option() {
  # Meson commonly formats option declarations with the name on the line
  # after `option(`, so match the quoted option-name line directly.
  grep -Eq "^[[:space:]]*['\"]$1['\"][[:space:]]*,|option[[:space:]]*\\([[:space:]]*['\"]$1['\"][[:space:]]*," "$OPTIONS"
}
mesa_options=(
  -Dgallium-drivers=radeonsi -Dvulkan-drivers=amd -Dvideo-codecs=all
  -Dplatforms=wayland,x11 -Dglx=dri -Degl=enabled -Dglvnd=enabled -Dgbm=enabled
  -Dgles1=enabled -Dgles2=enabled -Dshared-glapi=enabled -Dgallium-va=enabled
  -Dgallium-rusticl=true -Dgallium-rusticl-enable-drivers=radeonsi
  -Dllvm=enabled -Dbuild-tests=false '-Dtools=[]'
)
for argument in "${mesa_options[@]}"; do
  option=${argument%%=*}
  option=${option#-D}
  mesa_has_option "$option" || {
    printf 'build-amd-mesa: %s does not provide required Meson option %s.\n' "$TAG" "$option" >&2; exit 1;
  }
done
# Keep the AMD OpenCL implementation in the same Mesa payload as radeonsi.
# Rusticl is the maintained Gallium OpenCL frontend; Intel's independent Mesa
# build deliberately leaves it disabled.
mesa_has_option gallium-rusticl || {
  printf 'build-amd-mesa: %s does not provide Rusticl OpenCL support.\n' "$TAG" >&2; exit 1;
}
if mesa_has_option rust_std; then mesa_options+=(-Drust_std=2021); fi
# Rusticl needs a matching libclc development package. Fedora renamed it
# across releases (for example libclc-devel -> libclc22-devel), so resolve
# from the selected guest's enabled repositories instead of pinning Fedora 44.
libclc_package=''
for candidate in libclc-devel libclc22-devel; do
  if rpm -q --quiet "$candidate" || dnf -q repoquery --available --qf '%{name}' "$candidate" 2>/dev/null | grep -Fxq "$candidate"; then
    libclc_package=$candidate
    break
  fi
done
[[ -n $libclc_package ]] || { printf 'build-amd-mesa: no libclc development package is available for Rusticl in Fedora %s.\n' "${TMOS_FEDORA_RELEASE:-44}" >&2; exit 1; }
opencl_packages=("$libclc_package" rustc bindgen)
missing_opencl=()
# rustc may come from rustup and the bindgen binary from bindgen-cli, so accept
# a working tool on PATH before asking dnf for a package of the same name.
for package in "${opencl_packages[@]}"; do
  case $package in
    rustc|bindgen) command -v "$package" >/dev/null 2>&1 || missing_opencl+=("$package") ;;
    *) rpm -q --quiet "$package" || missing_opencl+=("$package") ;;
  esac
done
if ((${#missing_opencl[@]})); then
  if ((EUID == 0)); then dnf install -y "${missing_opencl[@]}"; else sudo dnf install -y "${missing_opencl[@]}"; fi
fi
# VDPAU is optional for this Wayland-only image; disable it when available.
for setting in gallium-vdpau=disabled; do
  if mesa_has_option "${setting%%=*}"; then
    mesa_options+=("-D$setting")
  fi
done
mesa_phase_complete "$MESA_PHASE_VALIDATE"

fingerprint_file="$WORK/configuration.txt"
{
  printf 'tag=%s\ncommit=%s\n' "$TAG" "$COMMIT"
  printf 'flags=--prefix=/usr --libdir=lib64 --buildtype=release --wrap-mode=nodownload'
  printf ' %s' "${mesa_options[@]}"
  printf '\n'
  cc --version | head -n 1
  c++ --version | head -n 1
  meson --version
  ninja --version
  for package in git gcc gcc-c++ make cmake meson ninja-build pkgconf-pkg-config \
      python3 python3-pip python3-mako python3-pyyaml python3-packaging \
      bison flex glslang libdrm-devel libedit-devel elfutils-libelf-devel libunwind-devel \
      llvm-devel clang clang-devel libvdpau-devel vulkan-loader-devel \
      vulkan-headers wayland-devel wayland-protocols-devel libX11-devel libXext-devel \
      libXfixes-devel libXrandr-devel libXxf86vm-devel libxcb-devel libxshmfence-devel \
      libzstd-devel expat-devel zlib-devel spirv-llvm-translator-devel \
      spirv-tools-devel libglvnd-devel; do
    rpm -q --qf '%{NAME}=%{VERSION}-%{RELEASE}.%{ARCH}\n' "$package" 2>/dev/null || true
  done
  for package in "${opencl_packages[@]}"; do
    rpm -q --qf '%{NAME}=%{VERSION}-%{RELEASE}.%{ARCH}\n' "$package" 2>/dev/null || true
  done
} >"$WORK/configuration.new"
cat "$LIBVA_SDK/usr/share/tmos/libva-build-manifest.json" >>"$WORK/configuration.new"
fingerprint=$(sha256sum "$WORK/configuration.new" | cut -d' ' -f1)
if [[ -s $PAYLOAD/share/tmos/mesa-build-manifest.json && -s $WORK/configuration.sha256 && \
      $(<"$WORK/configuration.sha256") == "$fingerprint" ]] && \
      bash "$ROOT/build/verify-amd-mesa-payload.sh" "$PAYLOAD"; then
  rm -f -- "$WORK/configuration.new"
  mesa_phase_complete "$MESA_PHASE_CONFIGURE" cached
  mesa_phase_complete "$MESA_PHASE_BUILD" cached
  mesa_phase_complete "$MESA_PHASE_INSTALL" cached
  mesa_phase_complete "$MESA_PHASE_PROMOTE" cached
  printf 'AMD Mesa %s already matches the current source, compiler, dependencies, and configuration.\n' "$TAG"
  exit 0
fi

rm -rf -- "$BUILD" "$STAGE"
mkdir -p "$STAGE"
tma_tool_progress "$MESA_PHASE_CONFIGURE" 'Configure AMD Mesa' none items \
  meson setup "$BUILD" "$SOURCE" \
  --prefix=/usr --libdir=lib64 --buildtype=release --wrap-mode=nodownload \
  "${mesa_options[@]}"
tma_tool_progress "$MESA_PHASE_BUILD" 'Compile AMD Mesa' auto items \
  ninja -C "$BUILD" -j"$(nproc)"
tma_tool_progress "$MESA_PHASE_INSTALL" 'Install Mesa to staging' none items \
  env DESTDIR="$STAGE" meson install -C "$BUILD"
[[ -s $STAGE/usr/lib64/libRusticlOpenCL.so ]] || { printf 'build-amd-mesa: Rusticl OpenCL library was not installed at /usr/lib64/libRusticlOpenCL.so.\n' >&2; exit 1; }
# Mesa installs a generic rusticl.icd as well as the project-owned entry below.
# Ship one registration only, so the ICD loader cannot enumerate the same
# Rusticl implementation twice in the target system.
rm -f -- "$STAGE/etc/OpenCL/vendors/rusticl.icd"
rusticl=/usr/lib64/libRusticlOpenCL.so
install -D -m 0644 /dev/stdin "$STAGE/etc/OpenCL/vendors/tmos-rusticl.icd" <<<"$rusticl"
libclc_runtime=$(pkg-config --variable=libexecdir libclc 2>/dev/null || true)
[[ $libclc_runtime == /usr/lib64/clc* && -d $libclc_runtime ]] || {
  printf 'build-amd-mesa: matching libclc runtime bitcode path is unavailable (reported: %s).\n' "${libclc_runtime:-none}" >&2; exit 1;
}
libclc_relative=${libclc_runtime#/usr/}
mkdir -p "$STAGE/usr/$(dirname -- "$libclc_relative")"
cp -a "$libclc_runtime" "$STAGE/usr/$libclc_relative"
[[ -d $STAGE/usr/lib64 && -d $STAGE/usr/share ]] || {
  printf 'build-amd-mesa: staged install is missing expected /usr/lib64 or /usr/share.\n' >&2; exit 1;
}
tmp_payload="$ROOT/gpu-amd/.mesa.new-${BASHPID}"
backup="$ROOT/gpu-amd/.mesa.backup-${BASHPID}"
rm -rf -- "$tmp_payload" "$backup"
cp -a "$STAGE/usr" "$tmp_payload"
mkdir -p "$tmp_payload/etc"
cp -a "$STAGE/etc/." "$tmp_payload/etc/"
mkdir -p "$tmp_payload/share/tmos"
version_file="$SOURCE/VERSION"
mesa_full_version=$(<"$version_file")
manifest="$tmp_payload/share/tmos/mesa-build-manifest.json"
  printf '{"version":"%s","tag":"%s","commit":"%s","gallium_drivers":"radeonsi","vulkan_drivers":"amd","opencl":"rusticl","opencl_drivers":"radeonsi","opencl_icd":"/etc/OpenCL/vendors/tmos-rusticl.icd","opencl_libclc_path":"/usr/%s","platforms":"wayland,x11","glx":"dri","glvnd":"enabled","video_codecs":"all","fingerprint":"%s"}\n' \
  "$mesa_full_version" "$TAG" "$COMMIT" "$libclc_relative" "$fingerprint" >"$manifest"
(
  cd "$tmp_payload"
  find . -type f ! -path './share/tmos/mesa-build-manifest.json' \
    ! -path './share/tmos/mesa-payload.sha256' -print0 | sort -z | xargs -0 sha256sum \
    >share/tmos/mesa-payload.sha256
)
printf '%s\n' "$fingerprint" >"$WORK/configuration.sha256.new"
if ! bash "$ROOT/build/verify-amd-mesa-payload.sh" "$tmp_payload"; then
  rm -rf -- "$tmp_payload"
  exit 1
fi
if [[ -e $PAYLOAD ]]; then mv -- "$PAYLOAD" "$backup"; fi
if ! mv -- "$tmp_payload" "$PAYLOAD"; then
  [[ ! -e $backup ]] || mv -- "$backup" "$PAYLOAD"
  exit 1
fi
if ! mv -- "$WORK/configuration.new" "$WORK/configuration.txt" || \
   ! mv -- "$WORK/configuration.sha256.new" "$WORK/configuration.sha256"; then
  rm -rf -- "$PAYLOAD"
  [[ ! -e $backup ]] || mv -- "$backup" "$PAYLOAD"
  printf 'build-amd-mesa: could not commit build fingerprint; restored prior payload.\n' >&2
  exit 1
fi
rm -rf -- "$backup"
mesa_phase_complete "$MESA_PHASE_PROMOTE"
printf 'Built and installed AMD-only Mesa %s (%s) to %s.\n' "$mesa_full_version" "$COMMIT" "$PAYLOAD"
