#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$ROOT/tmc"
die() { printf 'error: %s\n' "$*" >&2; exit 1; }
[[ -x "$APP" ]] || die "TMC app binary not found next to this script"
[[ -n "${WAYLAND_DISPLAY:-}" ]] || die "TMC needs a Wayland session"
APP_ID=tmc
LIFECYCLE="$ROOT/managed_app_lifecycle.sh"
[[ -f "$LIFECYCLE" ]] || LIFECYCLE="$ROOT/../TMA/scripts/managed_app_lifecycle.sh"
[[ -f "$LIFECYCLE" ]] || die "managed app lifecycle helper is missing"
source "$LIFECYCLE"
SYSTEMD_HELPER="$ROOT/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || SYSTEMD_HELPER="$ROOT/../TMA/scripts/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || die "app server systemd helper is missing"
source "$SYSTEMD_HELPER"
# Ask an existing instance to raise its window instead of silently no-opping.
# The activation socket appears a moment after the shell creates its window,
# so a repeated Super+C during startup retries briefly before giving up.
managed_status=0
tmos_managed_begin "$APP_ID" --on-running=activate || managed_status=$?
if ((managed_status == 20)); then
  if command -v gdbus >/dev/null 2>&1 && \
     gdbus call --session --dest org.gnome.Shell --object-path /org/tmos/Shell \
       --method org.tmos.Shell.ActivateApp tmc 9>&- 2>/dev/null | grep -q 'true'; then
    exit 0
  fi
  for _ in $(seq 1 20); do
    if "$APP" --activate 9>&-; then exit 0; fi
    sleep 0.1
  done
  # An older running build has no activation socket; the launch still
  # succeeded, so do not start a second instance.
  exit 0
elif ((managed_status != 0)); then
  exit "$managed_status"
fi
PORT=8650
BASE="http://127.0.0.1:$PORT"
health() { node -e 'fetch(process.argv[1],{signal:AbortSignal.timeout(1000)}).then(r=>process.exit(r.ok?0:1),()=>process.exit(1))' "$BASE/api/apps"; }
systemd_status=0
tmos_ensure_systemd_server tmc "$BASE/api/apps" || systemd_status=$?
((systemd_status == 1)) && die "TMC server unit exists but did not become ready"
if ! health; then
  node --experimental-default-type=module "$ROOT/src/index.js" 9>&- &
  PID=$!
  for _ in $(seq 1 150); do
    health && break
    kill -0 "$PID" 2>/dev/null || die "TMC server exited before it became ready"
    sleep 0.1
  done
  health || die "TMC server did not answer on $BASE"
fi
exec "$APP" 9>&-
