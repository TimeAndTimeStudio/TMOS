#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
APP_IDS=(tms tmv)

usage() {
  cat <<'EOF'
Usage: ./build-all-apps.sh [--list|--dry-run|--help]

Build and pack the managed apps in a fixed serial order:
  TMS -> TMV

--list     List the apps and their build entrypoints.
--dry-run  Print build commands without requesting sudo or running them.
--help     Show this help.
EOF
}

case "${1:-}" in
  --help|-h)
    [[ $# -eq 1 ]] || { usage >&2; exit 2; }
    usage
    exit 0
    ;;
  --list)
    [[ $# -eq 1 ]] || { usage >&2; exit 2; }
    for id in "${APP_IDS[@]}"; do
      printf '%s: bash %s/App/%s/build.sh\n' "${id^^}" "$ROOT" "${id^^}"
    done
    exit 0
    ;;
  --dry-run)
    [[ $# -eq 1 ]] || { usage >&2; exit 2; }
    for id in "${APP_IDS[@]}"; do
      app="${id^^}"
      printf '%s\n' "[$app] bash $ROOT/App/$app/build.sh"
    done
    exit 0
    ;;
  "") ;;
  *) usage >&2; exit 2 ;;
esac

source "$ROOT/App/TMB/scripts/tma_ui.sh"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMOS MANAGED APP BUILDS' "$ROOT" "$TMOS_LOG_ROOT/TMOS/build-all-apps/build-all-apps.log" "$0" "$@"
tma_ui_begin 'TMOS MANAGED APP BUILDS'

command -v sha256sum >/dev/null 2>&1 || { printf 'error: sha256sum is required\n' >&2; exit 1; }

# Register the full fixed sequence up front so apps waiting behind a failure
# remain visible as TODO instead of disappearing from the build screen.
for id in "${APP_IDS[@]}"; do
  app="${id^^}"
  tma_plan_register "managed-app-$id" "$app BUILD AND PACK"
done
tma_plan_lock

for index in "${!APP_IDS[@]}"; do
  id="${APP_IDS[$index]}"
  app="${id^^}"
  app_root="$ROOT/App/$app"
  version="$(<"$app_root/APP_VERSION")"
  bundle="$(tmos_app_output_dir "$app_root")/$id-$version"
  archive="$bundle.tar.gz"
  stage_id="managed-app-$id"
  run_id=${TMOS_CLI_RUN_DIR##*/}
  app_log_dir="$TMOS_LOG_ROOT/$app/build-all-apps/$run_id"
  app_log="$app_log_dir/output.log"
  app_events="$app_log_dir/events.jsonl"
  app_meta="$app_log_dir/metadata.json"
  mkdir -p -- "$app_log_dir"
  write_app_metadata() {
    local state=$1 code=$2 finished
    finished=$(date --iso-8601=seconds)
    cat >"$app_meta" <<EOF
{"owner":"$app","operation":"build-all-apps","parent_run":"$TMOS_CLI_RUN_DIR","started_at":"$app_started_at","finished_at":"$finished","status":"$state","exit_code":$code,"log":"$app_log","events":"$app_events"}
EOF
  }
  app_started_at=$(date --iso-8601=seconds)
  : >"$app_log" "$app_events"
  write_app_metadata running 0

  tma_plan_start "$stage_id" "$app BUILD AND PACK"
  status=0
  if [[ -n ${TMOS_CLI_EVENT_FILE:-} ]]; then
    TMOS_CLI_MIRROR_LOG_FILE="$app_log" TMOS_CLI_MIRROR_EVENT_FILE="$app_events" \
      tma_tool bash "$app_root/build.sh" || status=$?
  else
    set +e
    TMOS_CLI_MIRROR_LOG_FILE="$app_log" TMOS_CLI_MIRROR_EVENT_FILE="$app_events" \
      tma_tool bash "$app_root/build.sh" 2>&1 | tee -a -- "$app_log"
    status=${PIPESTATUS[0]}
    set -e
  fi
  if [[ $status == 0 ]]; then
    app_status=complete
    app_code=0
  else
    app_status=failed
    app_code=$status
    if [[ $status == 130 ]]; then
      tma_stage_fail "$stage_id" "${app} build or pack was interrupted by the user"
      printf '%s build/pack interrupted (exit 130); see the build log\n' "$app" >&2
    else
      tma_stage_fail "$stage_id" "${app} build or pack failed with exit code $status"
      printf 'error: %s build/pack failed (exit %s); see the build log\n' "$app" "$status" >&2
    fi
    write_app_metadata "$app_status" "$app_code"
    exit "$status"
  fi

  if [[ ! -d $bundle || ! -s $archive ]]; then
    tma_stage_fail "$stage_id" "${app} bundle or archive is missing"
    printf 'error: %s bundle/archive is missing: %s, %s\n' "$app" "$bundle" "$archive" >&2
    write_app_metadata failed 1
    exit 1
  fi
  printf '%s\n' "$bundle" "$archive"
  sha256sum "$archive"
  tma_artifact "$bundle" "$archive"
  tma_plan_done "$stage_id"
  write_app_metadata "$app_status" "$app_code"
done

printf 'Both managed apps built and packed successfully.\n'
