#!/usr/bin/env bash
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
source "$ROOT/App/TMA/scripts/tma_ui.sh"
export TMOS_CLI_SUDO_POLICY=none
apps=(TMC TMF TMG TML TMS TMT TMSSH TMV)

if [[ ${1:-} == -h || ${1:-} == --help ]]; then
    printf 'Usage: ./update.sh\n\nRuns each app update.sh in order: %s\n' "${apps[*]}"
    exit 0
fi
if (($#)); then
    printf 'Usage: ./update.sh\n' >&2
    exit 2
fi

# Check every entry before updating the first app.
for app in "${apps[@]}"; do
    [[ -x "$ROOT/App/$app/update.sh" ]] || {
        printf 'Missing executable update script: App/%s/update.sh\n' "$app" >&2
        exit 1
    }
done

tma_ui_bootstrap 'TMOS UPDATE ALL APPS' "$ROOT" "$ROOT/update.log" "$0" "$@"
tma_ui_begin 'TMOS UPDATE ALL APPS'
for app in "${apps[@]}"; do
    tma_plan_register "update-$app" "$app update"
done
tma_plan_lock

for app in "${apps[@]}"; do
    id="update-$app"
    tma_plan_start "$id" "$app update"
    if (cd "$ROOT/App/$app" && TMOS_CLI_PARENT_STAGE="$id" ./update.sh); then
        tma_plan_done "$id"
    else
        status=$?
        tma_stage_fail "$id" "exit $status" ''
        exit "$status"
    fi
done
