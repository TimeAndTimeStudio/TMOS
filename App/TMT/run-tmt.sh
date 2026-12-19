#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-15 15:40 +0700
#
# Runs the TMT server and the TMT desktop app together.
# Bundle layout only: this script sits next to the `tmt` binary (dist/).
#
#   ./run-tmt.sh                 start server + app (server first, waits for health)
#   ./run-tmt.sh --working-directory /path
#
# The TMT app takes no command-line argument of its own -- it refuses any you
# pass and exits, so this script passes none through.
#
# Windows share a detached server and each page owns its own terminal session.
# Closing one window must not terminate the server used by the other windows.
#
# Environment (passed through to the server):
#   TMT_PORT, TMT_LOG_LEVEL, TMT_SHELL, TMT_BACKEND

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$ROOT/tmt"

WORKING_DIRECTORY=""
INITIAL_COMMAND=""
while (($#)); do
  case "$1" in
    --working-directory)
      (($# >= 2)) || { printf 'error: --working-directory needs a path\n' >&2; exit 2; }
      WORKING_DIRECTORY="$2"
      shift 2
      ;;
    --command)
      (($# >= 2)) || { printf 'error: --command needs a command string\n' >&2; exit 2; }
      INITIAL_COMMAND="$2"
      shift 2
      ;;
    *) printf 'error: unsupported option: %s\n' "$1" >&2; exit 2 ;;
  esac
done

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

[[ -x "$APP" ]] || die "app binary not found next to this script — run this from dist/"
[[ -n "${WAYLAND_DISPLAY:-}" ]] || die "WAYLAND_DISPLAY is not set; the TMT app needs a Wayland session"
command -v flock >/dev/null || die "flock is required"
[[ -n "${XDG_RUNTIME_DIR:-}" ]] || die "XDG_RUNTIME_DIR is not set"
exec 9>"$XDG_RUNTIME_DIR/TMT.server.lock"
flock 9
SYSTEMD_HELPER="$ROOT/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || SYSTEMD_HELPER="$ROOT/../TMB/scripts/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || die "app server systemd helper is missing"
source "$SYSTEMD_HELPER"

PORT="${TMT_PORT:-8655}"
BASE="http://127.0.0.1:$PORT"
health() { node -e 'fetch(process.argv[1],{signal:AbortSignal.timeout(1000)}).then(r=>process.exit(r.ok?0:1),()=>process.exit(1))' "$BASE/api/health"; }
systemd_status=0
tmos_ensure_systemd_server tmt "$BASE/api/health" || systemd_status=$?
((systemd_status == 1)) && die "TMT server unit exists but did not become ready"

# --- server -------------------------------------------------------------------
NODE_PID=""
if health; then
  printf 'TMT server already running on %s — reusing it.\n' "$BASE"
else
  printf 'Starting the TMT server on %s ...\n' "$BASE"
  if [[ -n "${TMT_DATA_DIR:-}" && -n "${TMT_DATA_DIR//[[:space:]]/}" ]]; then
    DATA_DIR="$TMT_DATA_DIR"
  else
    DATA_DIR="$HOME/.tmt"
  fi
  mkdir -p "$DATA_DIR/logs"
  DATA_DIR="$(cd "$DATA_DIR" && pwd)"
  SERVER_LOG="$DATA_DIR/logs/server.log"
  TMT_MANAGED_SERVER=1 nohup bash -o pipefail -c '
    node --experimental-default-type=module "$1/src/index.js" 2>&1 |
      node "$1/src/core/log_sink.js" "$2"
  ' _ "$ROOT" "$SERVER_LOG" 9>&- </dev/null &
  NODE_PID=$!
  for _ in $(seq 1 150); do
    if health; then break; fi
    if ! kill -0 "$NODE_PID" 2>/dev/null; then
      die "the TMT server exited early (see its output above)"
    fi
    sleep 0.1
  done
  health || die "the TMT server did not answer on $BASE"
fi

if [[ -n "$INITIAL_COMMAND" && -z "$WORKING_DIRECTORY" ]]; then WORKING_DIRECTORY="$PWD"; fi
if [[ -n "$WORKING_DIRECTORY" ]]; then
  [[ -d "$WORKING_DIRECTORY" ]] || die "working directory does not exist: $WORKING_DIRECTORY"
node --input-type=module - "$BASE" "$WORKING_DIRECTORY" "$INITIAL_COMMAND" <<'JS'
const [base, cwd, command] = process.argv.slice(2);
const response = await fetch(`${base}/api/launch/terminal`, {
  method: 'POST', headers: { 'Content-Type': 'application/json' },
  body: JSON.stringify({ cwd, ...(command ? { command } : {}) }), signal: AbortSignal.timeout(10000),
});
if (!response.ok) throw new Error(`TMT could not open the requested directory: ${await response.text()}`);
JS
fi

# Release only the server-startup lock; every launch may create a new window.
flock -u 9
exec 9>&-
exec "$APP"
