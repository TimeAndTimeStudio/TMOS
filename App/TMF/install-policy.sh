#!/usr/bin/env bash
# Install TMF's named disk authorization messages separately from the app.
set -euo pipefail

# The same script also ships without the repository (live media/app bundles).
# Use the shared UI only when its complete runtime is available.
TMOS_UI_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
if [[ -f "$TMOS_UI_ROOT/build/with-cli-box.sh" && -f "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh" ]] && [[ ${1:-} != --check ]]; then
    source "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh"
    tma_ui_bootstrap 'TMF POLICY INSTALL' "$TMOS_UI_ROOT" "$TMOS_DATA_ROOT/log/TMF/install-policy/output.log" "$0" "$@"
    tma_ui_begin 'TMF POLICY INSTALL'
    tma_plan_singleton "action-${BASHPID}-install-policy" 'TMF POLICY INSTALL'
fi

TMF_POLICY_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TMF_POLICY_ROOTS=("$TMF_POLICY_ROOT")
TMF_POLICY_VERSION="$(cat "$TMF_POLICY_ROOT/APP_VERSION")"
TMF_POLICY_BUNDLE="$TMF_POLICY_ROOT/dist/tmf-$TMF_POLICY_VERSION"
if [[ -d "$TMF_POLICY_BUNDLE/src/disk-actions" ]]; then
  TMF_POLICY_ROOTS+=("$TMF_POLICY_BUNDLE")
fi

if [[ "${1:-}" == --check && $# == 1 ]]; then
  exec /usr/bin/node "$TMF_POLICY_ROOT/src/install-disk-policy.js" --check "${TMF_POLICY_ROOTS[@]}"
fi
if (( $# != 0 )); then
  printf 'Usage: %s [--check]\n' "$0" >&2
  exit 1
fi

if /usr/bin/node "$TMF_POLICY_ROOT/src/install-disk-policy.js" --check "${TMF_POLICY_ROOTS[@]}"; then
  printf 'TMF disk authorization messages are already installed.\n'
elif (( EUID == 0 )); then
  exec /usr/bin/node "$TMF_POLICY_ROOT/src/install-disk-policy.js" "${TMF_POLICY_ROOTS[@]}"
else
  exec /usr/bin/sudo /usr/bin/node "$TMF_POLICY_ROOT/src/install-disk-policy.js" "${TMF_POLICY_ROOTS[@]}"
fi
