#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-11 19:30 +0700
#
# Runs the TMF server and the TMF desktop app together.
# Bundle layout only: this script sits next to the `tmf` binary (dist/).
#
#   ./run-tmf.sh                 start server + app (server first, waits for health)
#
# Paths and file:// URLs are delivered to the local server; the native shell
# still receives no command-line arguments.
#
# The local server is detached from the app window. The XDG chooser may close
# the TMF window after a selection while its portal response is still in flight.
#
# Environment (passed through to the server):
#   TMF_PORT, TMF_LOG_LEVEL

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$ROOT/tmf"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }
log() { printf '==> %s\n' "$*"; }

[[ -x "$APP" ]] || die "app binary not found next to this script — run this from dist/"
[[ -n "${WAYLAND_DISPLAY:-}" ]] || die "WAYLAND_DISPLAY is not set; the TMF app needs a Wayland session"

PORT="${TMF_PORT:-8651}"
BASE="http://127.0.0.1:$PORT"
SERVER_SCRIPT="$ROOT/src/index.js"
EXPECTED_BUILD_ID="$(cat "$ROOT/build-id" 2>/dev/null || true)"
SYSTEMD_HELPER="$ROOT/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || SYSTEMD_HELPER="$ROOT/../TMB/scripts/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || die "app server systemd helper is missing"
source "$SYSTEMD_HELPER"
health_json() { node -e 'fetch(process.argv[1],{signal:AbortSignal.timeout(1000)}).then(async r=>{if(!r.ok)process.exit(1);process.stdout.write(await r.text())},()=>process.exit(1))' "$BASE/api/health"; }
health_matches_build() {
  local body
  body="$(health_json)" || return 1
  node -e 'let d="";process.stdin.setEncoding("utf8");process.stdin.on("data",x=>d+=x);process.stdin.on("end",()=>{try{const h=JSON.parse(d);process.exit(h.ok && String(h.buildId || "") === process.argv[1] ? 0 : 1)}catch{process.exit(1)}})' \
    "$EXPECTED_BUILD_ID" <<<"$body"
}

health_pid() {
  node -e 'let d="";process.stdin.setEncoding("utf8");process.stdin.on("data",x=>d+=x);process.stdin.on("end",()=>{try{const h=JSON.parse(d);const p=Number(h.pid);if(!h.ok||String(h.name||"").toLowerCase()!=="tmf"||!Number.isSafeInteger(p)||p<2)process.exit(1);console.log(p)}catch{process.exit(1)}})'
}

is_tmf_server_process() {
  local pid="$1" exe arg
  local -a args
  [[ "$pid" =~ ^[0-9]+$ && -O "/proc/$pid" && -r "/proc/$pid/cmdline" && -e "/proc/$pid/exe" ]] || return 1
  exe="$(readlink -f "/proc/$pid/exe" 2>/dev/null || true)"
  [[ "${exe##*/}" == node || "${exe##*/}" == nodejs ]] || return 1
  mapfile -d '' -t args <"/proc/$pid/cmdline" 2>/dev/null || return 1
  for arg in "${args[@]}"; do
    # The health endpoint already identifies this exact PID as TMF. Its bundle
    # can live in a versioned, installed, or user-selected directory, so don't
    # require one particular parent folder name here.
    [[ "$arg" == */src/index.js ]] && return 0
  done
  return 1
}

stop_stale_server() {
  local body pid
  body="$(health_json)" || die "port $PORT stopped responding before its server could be checked"
  pid="$(health_pid <<<"$body")" || die "port $PORT is serving an outdated or unrelated app; refusing to stop an unverified process"
  is_tmf_server_process "$pid" || die "port $PORT reports TMF, but PID $pid is not a verifiable TMF Node server; close that server and retry"
  log "Stopping outdated TMF server (PID $pid) …"
  kill -TERM "$pid" 2>/dev/null || true
  for _ in $(seq 1 50); do
    kill -0 "$pid" 2>/dev/null || return
    sleep 0.1
  done
  # Escalate only while the same, verified TMF process is still running.
  is_tmf_server_process "$pid" || return
  kill -KILL "$pid" 2>/dev/null || true
}

# --- server -------------------------------------------------------------------
NODE_PID=""
systemd_status=0
tmos_ensure_systemd_server tmf "$BASE/api/health" || systemd_status=$?
((systemd_status == 1)) && die "TMF server unit exists but did not become ready"
if health_matches_build; then
  printf 'TMF server already running on %s — reusing it.\n' "$BASE"
else
  if health_json >/dev/null 2>&1; then
    stop_stale_server
    for _ in $(seq 1 50); do
      health_json >/dev/null 2>&1 || break
      sleep 0.1
    done
    health_json >/dev/null 2>&1 && die "the old TMF server is still holding port $PORT"
  fi
  printf 'Starting the TMF server on %s ...\n' "$BASE"
  CACHE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/tmf"
  mkdir -p "$CACHE_DIR"
  nohup node --experimental-default-type=module "$ROOT/src/index.js" >>"$CACHE_DIR/server.log" 2>&1 </dev/null &
  NODE_PID=$!
  for _ in $(seq 1 150); do
    if health_matches_build; then break; fi
    if ! kill -0 "$NODE_PID" 2>/dev/null; then
      die "the TMF server exited early (see its output above)"
    fi
    sleep 0.1
  done
  health_matches_build || die "the TMF server did not start with the current build on $BASE"
fi

# --- app ----------------------------------------------------------------------
if (($#)); then
  node --input-type=module - "$BASE" "$@" <<'JS'
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import fs from 'node:fs/promises';
const [base, ...targets] = process.argv.slice(2);
const paths = [];
for (const target of targets) {
  if (target.startsWith('-')) throw new Error(`Unsupported option: ${target}`);
  if (/^[a-z][a-z0-9+.-]*:/i.test(target) && !target.startsWith('file:')) {
    throw new Error('TMF accepts local file:// URLs and filesystem paths only');
  }
  const resolved = target.startsWith('file:') ? fileURLToPath(target) : path.resolve(target);
  await fs.access(resolved);
  paths.push(resolved);
}
const response = await fetch(`${base}/api/launch/open`, {
  method: 'POST', headers: { 'Content-Type': 'application/json' },
  body: JSON.stringify({ paths }), signal: AbortSignal.timeout(10000),
});
if (!response.ok) throw new Error(`TMF could not open the requested paths: ${await response.text()}`);
JS
fi
exec "$APP"
