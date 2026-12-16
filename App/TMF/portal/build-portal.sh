#!/usr/bin/env bash
set -euo pipefail
TMOS_SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# Pack/update compile this helper after copying it outside the source tree.
# The shared runner exports the original source root for that case.
TMOS_REPO_ROOT="${TMOS_SOURCE_ROOT:-$TMOS_SCRIPT_DIR}"
if [[ ! -f "$TMOS_REPO_ROOT/config/release.conf" || ! -f "$TMOS_REPO_ROOT/build/tmos-cli.sh" ]]; then TMOS_REPO_ROOT="$TMOS_SCRIPT_DIR"; fi
while [[ $TMOS_REPO_ROOT != / && ( ! -f $TMOS_REPO_ROOT/config/release.conf || ! -f $TMOS_REPO_ROOT/build/tmos-cli.sh ) ]]; do TMOS_REPO_ROOT="$(dirname -- "$TMOS_REPO_ROOT")"; done
[[ -f $TMOS_REPO_ROOT/config/release.conf && -f $TMOS_REPO_ROOT/build/tmos-cli.sh ]] || { printf 'error: cannot locate TMOS repository root\n' >&2; exit 1; }
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMF PORTAL BUILD' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/App/TMF/portal/build-portal.log" "$0" "$@"
tma_ui_begin 'TMF PORTAL BUILD'
tma_plan_singleton "action-${BASHPID}-tmf-portal-build" 'TMF PORTAL BUILD'
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUTPUT="${1:-$HERE/tmf-portal}"
CXX="${CXX:-g++}"
command -v "$CXX" >/dev/null || { printf 'A C++ compiler is required to build the TMF portal.\n' >&2; exit 1; }
command -v pkg-config >/dev/null || { printf 'pkg-config is required to build the TMF portal.\n' >&2; exit 1; }
"$CXX" -std=c++17 -O2 -Wall -Wextra "$HERE/tmf-portal.cpp" -o "$OUTPUT" $(pkg-config --cflags --libs gio-2.0)
