#!/usr/bin/env bash
set -euo pipefail
TMOS_SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TMOS_REPO_ROOT="$TMOS_SCRIPT_DIR"
while [[ $TMOS_REPO_ROOT != / && ( ! -f $TMOS_REPO_ROOT/config/release.conf || ! -f $TMOS_REPO_ROOT/build/tmos-cli.sh ) ]]; do TMOS_REPO_ROOT="$(dirname -- "$TMOS_REPO_ROOT")"; done
[[ -f $TMOS_REPO_ROOT/config/release.conf && -f $TMOS_REPO_ROOT/build/tmos-cli.sh ]] || { printf 'error: cannot locate TMOS repository root\n' >&2; exit 1; }
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMF DEPENDENCIES' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/App/TMF/install-deps.log" "$0" "$@"
tma_ui_begin 'TMF DEPENDENCIES'
tma_plan_singleton "action-${BASHPID}-tmf-dependencies" 'TMF DEPENDENCIES'

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

command -v dnf >/dev/null || die "dnf is required to install TMF build dependencies"
command -v rpm >/dev/null || die "rpm is required to check TMF build dependencies"

REQUIRED=(gcc-c++ pkgconf-pkg-config glib2-devel LibRaw-samples)
missing=()
for package in "${REQUIRED[@]}"; do
  rpm -q "$package" >/dev/null 2>&1 || missing+=("$package")
done

if ((${#missing[@]})); then
  sudo dnf install -y "${missing[@]}"
fi

still_missing=()
for package in "${REQUIRED[@]}"; do
  rpm -q "$package" >/dev/null 2>&1 || still_missing+=("$package")
done
((${#still_missing[@]} == 0)) || die "TMF build dependencies are still missing: ${still_missing[*]}"

printf 'TMF build dependencies are ready: %s\n' "${REQUIRED[*]}"
