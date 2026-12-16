#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD COLLECT RPMS' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD COLLECT RPMS'
tma_plan_singleton "action-${BASHPID}-collect-rpms" 'TMOS BUILD COLLECT RPMS'
COLLECT_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $COLLECT_STAGE ]]; then
    tma_progress_phase "$COLLECT_STAGE" rpm-checksum 'Verify RPMs and record checksums' 1
fi

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
RPM_DIR="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload/rpms"
MANIFEST="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload/rpm-manifest.sha256"
for tool in rpm rpmkeys sha256sum; do
    command -v "$tool" >/dev/null || { printf 'collect-rpms: missing %s\n' "$tool" >&2; exit 1; }
done
KEY="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/payload/keys/RPM-GPG-KEY-fedora-${TMOS_FEDORA_RELEASE:-44}-primary"
[[ -d "$RPM_DIR" ]] || { printf 'collect-rpms: run build/resolve-packages.sh first.\n' >&2; exit 1; }
shopt -s nullglob
rpms=("$RPM_DIR"/*.rpm)
((${#rpms[@]} > 0)) || { printf 'collect-rpms: no RPM payload found.\n' >&2; exit 1; }

manifest_tmp="$MANIFEST.tmp"
: > "$manifest_tmp"
bash "$TMOS_REPO_ROOT/build/verify-fedora-rpm-signatures.sh" "$KEY" "${rpms[@]}"
checked=0
for package in "${rpms[@]}"; do
    nevra=$(rpm -qp --qf '%{NEVRA}' "$package")
    digest=$(sha256sum "$package")
    digest=${digest%% *}
    printf '%s  %s\n' "$digest" "$nevra" >> "$manifest_tmp"
    checked=$((checked + 1))
    [[ -z $COLLECT_STAGE ]] || tma_progress_update "$COLLECT_STAGE" rpm-checksum \
        "$checked" "${#rpms[@]}" rpms counter
done
LC_ALL=C sort -o "$MANIFEST" "$manifest_tmp"
rm -f -- "$manifest_tmp"
printf 'Recorded checksums for %s Fedora %s profile RPMs in %s\n' \
    "${#rpms[@]}" "${TMOS_FEDORA_RELEASE:-44}" "$MANIFEST"
