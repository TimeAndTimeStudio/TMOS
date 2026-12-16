#!/usr/bin/env bash
set -Eeuo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
DATA=$(cd -- "${TMOS_DATA_ROOT:-$ROOT/../TMOS-data}" && pwd -P)
MODE=${1:---dry-run}
STAMP=$(date +%Y%m%d-%H%M%S)-$$

usage() {
  printf 'Usage: %s [--dry-run|--apply]\n' "$0" >&2
}
case "$MODE" in
  --dry-run) ;;
  --apply) ;;
  *) usage; exit 2 ;;
esac
[[ $# -le 1 ]] || { usage; exit 2; }
[[ $ROOT != "$DATA" && $DATA != "$ROOT"/* ]] || {
  printf 'cleanup: data root must be outside the TMOS source tree: %s\n' "$DATA" >&2
  exit 2
}
[[ -f $ROOT/build.sh && -d $ROOT/App && -d $ROOT/installer ]] || {
  printf 'cleanup: refusing unexpected source root: %s\n' "$ROOT" >&2
  exit 2
}

assert_no_active_builds() {
  local proc pid comm cwd cmdline
  for proc in /proc/[0-9]*; do
    pid=${proc##*/}
    [[ $pid == $$ || $pid == $PPID ]] && continue
    [[ -r $proc/cmdline && -r $proc/comm ]] || continue
    IFS= read -r comm <"$proc/comm" || true
    case $comm in
      bash|sh|node|ninja|meson|gcc|g\+\+|cc|clang|clang\+\+|make|cmake|rpmbuild|dracut|mksquashfs|tmos-cli) ;;
      *) continue ;;
    esac
    cmdline=$(tr '\0' ' ' <"$proc/cmdline" 2>/dev/null || true)
    cwd=$(readlink -f -- "$proc/cwd" 2>/dev/null || true)
    if [[ $cmdline == *"$ROOT"* || ( -n $cwd && ( $cwd == "$ROOT"/* || $cwd == "$DATA/work"/* ) && $comm != bash && $comm != sh && $comm != node ) ]]; then
      if [[ $cmdline =~ (^|[[:space:]/])(build|update|pack)(-all-apps)?\.sh([[:space:]]|$) ||
            $cmdline == *build-usb.sh* || $cmdline == *write-usb.sh* ||
            $cmdline == *build-mesa.sh* || $cmdline == *build-tmos.sh* ||
            ( -n $cwd && ( $cwd == "$ROOT"/* || $cwd == "$DATA/work"/* ) && $comm != bash && $comm != sh && $comm != node ) ]]; then
        printf 'cleanup: active build process detected (pid %s, %s): %s\n' "$pid" "$comm" "$cmdline" >&2
        return 1
      fi
    fi
  done
}
[[ $MODE != --apply ]] || assert_no_active_builds

move_path() {
  local source=$1 destination=$2
  [[ -e $source || -L $source ]] || return 0
  [[ ! -e $destination && ! -L $destination ]] || {
    printf 'cleanup: destination already exists; refusing to overwrite: %s\n' "$destination" >&2
    return 1
  }
  if [[ $MODE == --dry-run ]]; then
    printf 'MOVE   %s -> %s\n' "$source" "$destination"
  else
    mkdir -p -- "$(dirname -- "$destination")"
    mv -- "$source" "$destination"
    printf 'MOVED  %s -> %s\n' "$source" "$destination"
  fi
}

remove_path() {
  local target=$1
  [[ -e $target || -L $target ]] || return 0
  if [[ $MODE == --dry-run ]]; then
    printf 'REMOVE %s\n' "$target"
  else
    rm -rf --one-file-system -- "$target"
    printf 'REMOVED %s\n' "$target"
  fi
}

printf 'TMOS source: %s\nTMOS data:   %s\nMode:        %s\n' "$ROOT" "$DATA" "$MODE"

# Keep user reports, VM recovery snapshots, historical CLI logs, old shared
# source copies with their nested .git data, reusable host tools, and app tools.
move_path "$ROOT/out/vm-backups" "$DATA/legacy/vm-backups-$STAMP"
move_path "$ROOT/out/test-reports" "$DATA/output/reports/tmos-test-reports-$STAMP"
move_path "$ROOT/out/tmt-scrollback-regression" "$DATA/output/reports/tmt-scrollback-regression-$STAMP"
move_path "$ROOT/out/diagnostics" "$DATA/output/reports/tmos-diagnostics-$STAMP"
move_path "$ROOT/out/logs" "$DATA/log/TMOS/legacy-runs-$STAMP"
move_path "$ROOT/out/script-logs" "$DATA/log/TMOS/legacy-script-logs-$STAMP"
move_path "$ROOT/out/qemu-runtime" "$DATA/work/TMOS/qemu-runtime"
move_path "$ROOT/out/repo-tools" "$DATA/tools/repo-tools"
move_path "$ROOT/out/rpm-tools" "$DATA/tools/rpm-tools"
move_path "$ROOT/out/squashfs-tools" "$DATA/tools/squashfs-tools"
move_path "$ROOT/out/tools" "$DATA/tools/build-tools"
move_path "$ROOT/out/references/appindicator" "$DATA/cache/references/appindicator"
move_path "$ROOT/docs/url-inventory.json" "$DATA/output/reports/tmos-url-inventory-$STAMP.json"
move_path "$ROOT/docs/url-inventory.html" "$DATA/output/reports/tmos-url-inventory-$STAMP.html"
move_path "$ROOT/App/TMA/session-ses_eea6.md" "$DATA/legacy/project-notes/session-ses_eea6-$STAMP.md"
move_path "$ROOT/App/TMS/tools/scrcpy" "$DATA/work/apps/TMS/scrcpy"

for log_name in "$ROOT/App/TMA"/*.log; do
  [[ -f $log_name ]] || continue
  move_path "$log_name" "$DATA/log/TMA/legacy-$STAMP/$(basename -- "$log_name")"
done
for app in TMC TMF TMG TML TMS TMT TMV; do
  move_path "$ROOT/App/$app/tma" "$DATA/legacy/apps/$app/tma-cache-$STAMP"
  for log_name in "$ROOT/App/$app"/*.log; do
    [[ -f $log_name ]] || continue
    move_path "$log_name" "$DATA/log/$app/legacy-$STAMP/$(basename -- "$log_name")"
  done
done
for log_name in "$ROOT"/*.log; do
  [[ -f $log_name ]] || continue
  move_path "$log_name" "$DATA/log/TMOS/legacy-$STAMP/$(basename -- "$log_name")"
done

# Preserve generated app bundles outside the source tree. TMB has a dedicated
# browser staging directory consumed by stage-tmos-apps.cjs.
for app_dir in "$ROOT"/App/*; do
  [[ -d $app_dir ]] || continue
  [[ -d $app_dir/dist ]] || continue
  app_id=$(basename -- "$app_dir")
  if [[ $app_id == TMB ]]; then
    move_path "$app_dir/dist" "$DATA/output/apps/TMB/browser"
  else
    move_path "$app_dir/dist" "$DATA/output/apps/$app_id"
  fi
done
remove_path "$ROOT/App/TMA/build/browser"
remove_path "$ROOT/build/__pycache__"
remove_path "$ROOT/tests/__pycache__"
remove_path "$ROOT/tests/qemu/__pycache__"
if [[ $MODE == --apply && -d $ROOT/out ]]; then
  find "$ROOT/out" -type d ! -perm -u+w -exec chmod u+w -- {} +
fi
remove_path "$ROOT/out"

if [[ $MODE == --apply ]]; then
  rmdir --ignore-fail-on-non-empty "$ROOT/App/TMA/build" "$ROOT/ffbuild" 2>/dev/null || true
  printf 'Cleanup complete. Preserved logs, reports, VM backups, reusable tools, shared-copy git data, and TMS scrcpy outside TMOS.\n'
else
  printf 'Dry run only. Re-run with --apply to perform the listed moves and removals.\n'
fi
