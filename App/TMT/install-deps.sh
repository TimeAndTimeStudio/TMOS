#!/usr/bin/env bash
set -euo pipefail
TMOS_SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TMOS_REPO_ROOT="$TMOS_SCRIPT_DIR"
while [[ $TMOS_REPO_ROOT != / && ( ! -f $TMOS_REPO_ROOT/config/release.conf || ! -f $TMOS_REPO_ROOT/build/tmos-cli.sh ) ]]; do TMOS_REPO_ROOT="$(dirname -- "$TMOS_REPO_ROOT")"; done
[[ -f $TMOS_REPO_ROOT/config/release.conf && -f $TMOS_REPO_ROOT/build/tmos-cli.sh ]] || { printf 'error: cannot locate TMOS repository root\n' >&2; exit 1; }
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMT DEPENDENCIES' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/App/TMT/install-deps.log" "$0" "$@"
tma_ui_begin 'TMT DEPENDENCIES'
tma_plan_singleton "action-${BASHPID}-tmt-dependencies" 'TMT DEPENDENCIES'

die() { printf 'install-deps: %s\n' "$*" >&2; exit 1; }

for compiler in cc gcc clang; do
  if command -v "$compiler" >/dev/null 2>&1; then
    printf 'C compiler is ready: %s\n' "$(command -v "$compiler")"
    exit 0
  fi
done

command -v rpm >/dev/null 2>&1 || die 'rpm is required to install the C compiler on Fedora.'
command -v dnf >/dev/null 2>&1 || die 'dnf is required to install the C compiler on Fedora.'

if rpm -q --quiet gcc; then
  :
elif ((EUID == 0)); then
  dnf install -y gcc
elif command -v sudo >/dev/null 2>&1; then
  sudo dnf install -y gcc
else
  die 'sudo is required to install gcc.'
fi

for compiler in cc gcc clang; do
  if command -v "$compiler" >/dev/null 2>&1; then
    printf 'C compiler is ready: %s\n' "$(command -v "$compiler")"
    exit 0
  fi
done

die 'gcc installation finished, but no C compiler command (cc, gcc, clang) is available.'
