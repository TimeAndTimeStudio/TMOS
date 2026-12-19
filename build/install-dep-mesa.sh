#!/usr/bin/env bash
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMB/scripts/tma_ui.sh"
: "${TMOS_CLI_SUDO_POLICY:=required}"
export TMOS_CLI_SUDO_POLICY
tma_ui_bootstrap 'TMOS MESA BUILD DEPENDENCIES' "$ROOT" "$TMOS_LOG_ROOT/TMOS/mesa-dependencies/output.log" "$0" "$@"
tma_ui_begin 'TMOS MESA BUILD DEPENDENCIES'
tma_plan_singleton "action-${BASHPID}-mesa-deps" 'TMOS MESA BUILD DEPENDENCIES'

packages=(
  git gcc gcc-c++ make cmake meson ninja-build pkgconf-pkg-config
  python3 python3-pip python3-mako python3-pyyaml python3-packaging
  bison flex glslang libdrm-devel libedit-devel elfutils-libelf-devel libunwind-devel
  # libva-devel supplies the pkg-config the KMS media broker needs; a cached
  # build skips build-libva.sh, which is the only other installer of it.
  libva-devel
  llvm-devel clang clang-devel libvdpau-devel vulkan-loader-devel
  vulkan-headers wayland-devel wayland-protocols-devel libX11-devel libXext-devel
  libXfixes-devel libXrandr-devel libXxf86vm-devel libxcb-devel libxshmfence-devel
  libzstd-devel expat-devel zlib-devel spirv-llvm-translator-devel
  spirv-tools-devel libglvnd-devel
)
missing=()
for package in "${packages[@]}"; do rpm -q --quiet "$package" || missing+=("$package"); done
# Fedora's zlib-ng compatibility development package supplies the same zlib
# headers, linker symlink, and pkg-config module needed by Mesa.
if rpm -q --quiet zlib-ng-compat-devel; then
  filtered_missing=()
  for package in "${missing[@]}"; do
    [[ $package == zlib-devel ]] || filtered_missing+=("$package")
  done
  missing=("${filtered_missing[@]}")
fi
if ((${#missing[@]})); then
  printf 'Installing Mesa build packages: %s\n' "${missing[*]}"
  if ((EUID == 0)); then
    dnf install -y "${missing[@]}"
  else
    sudo dnf install -y "${missing[@]}"
  fi
fi
for tool in git cc c++ make cmake meson ninja pkg-config python3; do
  command -v "$tool" >/dev/null 2>&1 || { printf 'Mesa dependencies did not provide %s.\n' "$tool" >&2; exit 1; }
done
printf 'Mesa AMD/Wayland build dependencies are ready.\n'
