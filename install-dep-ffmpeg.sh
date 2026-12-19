#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMOS FFmpeg dependencies' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS FFmpeg dependencies'
tma_plan_singleton "action-${BASHPID}-ffmpeg-deps" 'Install FFmpeg dependencies'
DEPS_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $DEPS_STAGE ]]; then
    tma_progress_phase "$DEPS_STAGE" ffmpeg-host 'Check Fedora build host' 1
    tma_progress_phase "$DEPS_STAGE" ffmpeg-packages 'Check required FFmpeg packages' 1
    tma_progress_phase "$DEPS_STAGE" ffmpeg-install 'Install missing FFmpeg packages' 1
    tma_progress_phase "$DEPS_STAGE" ffmpeg-verify 'Verify FFmpeg build capabilities' 1
fi

die() { printf 'install-dep-ffmpeg: %s\n' "$*" >&2; exit 1; }

command -v rpm >/dev/null || die 'rpm is required; this script supports Fedora.'
command -v dnf >/dev/null || die 'dnf is required; this script supports Fedora.'

fedora_release=$(rpm -E '%{fedora}')
[[ "$fedora_release" == "${TMOS_FEDORA_RELEASE:-44}" ]] || die "Fedora ${TMOS_FEDORA_RELEASE:-44} is required (found Fedora ${fedora_release})."
host_arch=$(rpm -E '%{_arch}')
[[ "$host_arch" == x86_64 ]] || die "x86_64 is required (found ${host_arch})."
[[ -z $DEPS_STAGE ]] || tma_progress_update "$DEPS_STAGE" ffmpeg-host 1 1 checks counter

packages=(
    gcc gcc-c++ make git nasm pkgconf-pkg-config
    meson ninja-build openssl-devel libdrm-devel sdl2-compat-devel
    freetype-devel harfbuzz-devel zlib-ng-compat-devel lame-devel
)
missing=()
checked=0
for package in "${packages[@]}"; do
    rpm -q --quiet "$package" || missing+=("$package")
    checked=$((checked + 1))
    [[ -z $DEPS_STAGE ]] || tma_progress_update "$DEPS_STAGE" ffmpeg-packages \
        "$checked" "${#packages[@]}" packages counter
done

install_missing_packages() { dnf install -y "$@"; }

if ((${#missing[@]})); then
    if ((EUID == 0)); then
        if [[ -n $DEPS_STAGE ]]; then
            tma_tool_progress ffmpeg-install 'Install missing FFmpeg packages' dnf5 packages \
                dnf install -y "${missing[@]}"
        else
            install_missing_packages "${missing[@]}"
        fi
    elif command -v sudo >/dev/null; then
        if [[ -n $DEPS_STAGE ]]; then
            tma_tool_progress ffmpeg-install 'Install missing FFmpeg packages' dnf5 packages \
                sudo dnf install -y "${missing[@]}"
        else
            sudo dnf install -y "${missing[@]}"
        fi
    else
        die "sudo is required to install missing build dependencies: ${missing[*]}"
    fi
fi
[[ -z $DEPS_STAGE || ${#missing[@]} -gt 0 ]] || tma_progress_update "$DEPS_STAGE" ffmpeg-install 1 1 packages counter

ROOT="$TMOS_REPO_ROOT"
LIBVA_SDK="$TMOS_DATA_ROOT/sdk/libva/${TMOS_LIBVA_VERSION:-2.23.0}"
if [[ ! -s "$LIBVA_SDK/usr/lib64/pkgconfig/libva.pc" || ! -s "$LIBVA_SDK/usr/lib64/pkgconfig/libva-drm.pc" ]]; then
    bash "$ROOT/build/build-libva.sh"
fi
source "$ROOT/build/libva-sdk-env.sh"
tmos_prepare_libva_sdk

for tool in cc c++ make git nasm pkg-config; do
    command -v "$tool" >/dev/null || die "installation did not provide required tool: $tool"
done
pkg-config --exists openssl libva libva-drm libdrm sdl2 freetype2 harfbuzz zlib || die 'development files for OpenSSL, project-built VA-API (including its DRM backend), DRM, SDL2, FreeType, HarfBuzz, or zlib are still missing.'
[[ -z $DEPS_STAGE ]] || tma_progress_update "$DEPS_STAGE" ffmpeg-verify 1 1 checks counter

printf 'FFmpeg build tools and development dependencies are installed.\n'
