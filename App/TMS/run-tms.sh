#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-16 11:00 +0700
#
# Runs the TMS server and the TMS window together.
# Bundle layout only: this script sits next to the `tms` binary (dist/).
#
#   ./run-tms.sh                 start server + window (server first, waits
#                                for health)
#
# A duplicate launch exits successfully without changing the running app.
# Closing the main window always stops its server, including a reused server.
#
# Environment (passed through to the server):
#   TMS_PORT, TMS_LOG_LEVEL, TMS_DATA_DIR

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$ROOT/tms"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }
log() { printf '==> %s\n' "$*"; }

[[ -x "$APP" ]] || die "app binary not found next to this script — run this from dist/"
[[ -n "${WAYLAND_DISPLAY:-}" ]] || die "WAYLAND_DISPLAY is not set; the TMS window needs a Wayland session"
if [[ -n "${XDG_RUNTIME_DIR:-}" && "$XDG_RUNTIME_DIR" == /* ]]; then
  # TMA listens here for GPU-composited DMA-BUF preview frames. The media
  # engine inherits this exact path from the server process.
  export TMS_KMS_PREVIEW_SOCKET="$XDG_RUNTIME_DIR/tms-kms-preview-$(id -u).sock"
  # The media process also listens here for overlay DMA-BUFs from TMA.
  export TMS_KMS_OVERLAY_SOCKET="$XDG_RUNTIME_DIR/tms-kms-overlay-$(id -u).sock"
fi
GPU_ABI="$(sed -n 's/^#define TMS_KMS_GPU_COMPOSITOR_ABI_VERSION \([0-9][0-9]*\)u$/\1/p' \
  "$(dirname -- "${BASH_SOURCE[0]}")/src/media/kms-gpu-compositor.h" 2>/dev/null || true)"
[[ -x "$ROOT/check-native-bridge.sh" ]] || die "TMS native bridge checker is missing; repack TMS"
"$ROOT/check-native-bridge.sh" "$ROOT/tms" || die "TMS native GPU bridge requires a matching Chromium shell build"
[[ -x /usr/bin/ffmpeg ]] ||
  die "TMOS FFmpeg is missing at /usr/bin/ffmpeg — install the tmos-ffmpeg package"
[[ -x "$ROOT/tools/tms-kms-client" ]] ||
  die "DRM/KMS client is missing — repack TMS with ./pack.sh"
[[ -x "$ROOT/tools/tms-kms-gpu-probe" ]] ||
  die "DRM/KMS GPU probe is missing — repack TMS with ./pack.sh"
[[ -x "$ROOT/tools/tms-kms-media" && -s "$ROOT/tools/tms-kms-media.abi" ]] ||
  die "TMOS FFmpeg DRM/KMS media engine is missing — repack TMS with ./pack.sh"
"$ROOT/check-ffmpeg-runtime.sh" /usr/bin/ffmpeg "$ROOT/tools/tms-kms-media" "$GPU_ABI" ||
  die "TMOS FFmpeg package/runtime mismatch — reinstall the matching tmos-ffmpeg package"
[[ "$("$ROOT/tools/tms-kms-media" --version 2>/dev/null || true)" == "$(cat "$ROOT/tools/tms-kms-media.abi")" ]] ||
  die "TMOS FFmpeg DRM/KMS media engine ABI mismatch — run ./update.sh"
[[ "$("$ROOT/tools/tms-kms-gpu-probe" --version 2>/dev/null || true)" == "TMS_KMS_GPU_PROBE_ABI=$GPU_ABI" ]] ||
  die "DRM/KMS GPU probe ABI is incompatible — run ./update.sh"
[[ -s "$ROOT/tools/libtms-kms-gpu.so" ]] ||
  die "DRM/KMS GPU compositor is missing — repack TMS with ./pack.sh"
[[ "$GPU_ABI" =~ ^[0-9]+$ && -s "$ROOT/tools/libtms-kms-gpu.so.abi" && \
   "$(cat "$ROOT/tools/libtms-kms-gpu.so.abi")" == "$GPU_ABI" ]] ||
  die "DRM/KMS GPU compositor ABI is missing or incompatible — run ./update.sh"
# Serialize startup before either a backend or window is created.
APP_ID=tms
LIFECYCLE="$ROOT/managed_app_lifecycle.sh"
[[ -f "$LIFECYCLE" ]] || LIFECYCLE="$ROOT/../TMA/scripts/managed_app_lifecycle.sh"
[[ -f "$LIFECYCLE" ]] || die "managed app lifecycle helper is missing"
source "$LIFECYCLE"
SYSTEMD_HELPER="$ROOT/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || SYSTEMD_HELPER="$ROOT/../TMA/scripts/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || die "app server systemd helper is missing"
source "$SYSTEMD_HELPER"
tmos_managed_begin "$APP_ID"

PORT="${TMS_PORT:-8654}"
BASE="http://127.0.0.1:$PORT"
health() { node -e 'fetch(process.argv[1],{signal:AbortSignal.timeout(1000)}).then(r=>process.exit(r.ok?0:1),()=>process.exit(1))' "$BASE/api/health"; }
systemd_status=0
tmos_ensure_systemd_server tms "$BASE/api/health" || systemd_status=$?
((systemd_status == 1)) && die "TMS server unit exists but did not become ready"
# --- server -------------------------------------------------------------------
NODE_PID=""
if health; then
  EXPECTED_API="$(node --input-type=module -e 'import fs from "node:fs"; import crypto from "node:crypto"; console.log(crypto.createHash("sha256").update(fs.readFileSync(process.argv[1])).digest("hex"))' "$ROOT/src/server/routes.js")"
  RUNNING_API="$(node --input-type=module -e 'const r=await fetch(process.argv[1],{signal:AbortSignal.timeout(1000)}); if(!r.ok)process.exit(1); console.log((await r.json()).apiRevision||"")' "$BASE/api/health")"
  [[ "$RUNNING_API" == "$EXPECTED_API" ]] || die "an outdated TMS server is running on $BASE. Stop that server and start TMS again."
  printf 'TMS server already running on %s — reusing it.\n' "$BASE"
else
  printf 'Starting the TMS server on %s ...\n' "$BASE"
  node --experimental-default-type=module "$ROOT/src/index.js" 9>&- &
  NODE_PID=$!
  for _ in $(seq 1 150); do
    if health; then break; fi
    if ! kill -0 "$NODE_PID" 2>/dev/null; then
      die "the TMS server exited early (see its output above)"
    fi
    sleep 0.1
  done
  health || die "the TMS server did not answer on $BASE"
fi

# --- window + cleanup ---------------------------------------------------------
exec "$APP" 9>&-
# The shared lifecycle exit hook stops the matching server and app processes.
