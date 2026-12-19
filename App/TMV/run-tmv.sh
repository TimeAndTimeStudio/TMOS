#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$ROOT/tmv"
PORT=8656
BASE="http://127.0.0.1:$PORT"
die(){ printf 'error: %s\n' "$*" >&2; exit 1; }
[[ -x "$APP" ]] || die 'TMV shell was not found next to this script'
[[ -n "${WAYLAND_DISPLAY:-}" ]] || die 'TMV needs a Wayland session'
command -v ffmpeg >/dev/null || die 'FFmpeg is required for preview and export'
command -v ffprobe >/dev/null || die 'ffprobe is required to read imported media metadata'
command -v ffplay >/dev/null || die 'ffplay is required for preview audio'
APP_ID=tmv
LIFECYCLE="$ROOT/managed_app_lifecycle.sh"
[[ -f "$LIFECYCLE" ]] || LIFECYCLE="$ROOT/../TMB/scripts/managed_app_lifecycle.sh"
[[ -f "$LIFECYCLE" ]] || die 'managed app lifecycle helper is missing'
source "$LIFECYCLE"
SYSTEMD_HELPER="$ROOT/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || SYSTEMD_HELPER="$ROOT/../TMB/scripts/app_server_systemd.sh"
[[ -f "$SYSTEMD_HELPER" ]] || die 'app server systemd helper is missing'
source "$SYSTEMD_HELPER"
tmos_managed_begin "$APP_ID"
GPU_HELPER="$ROOT/select-vaapi-device.sh"
[[ -f $GPU_HELPER ]] || GPU_HELPER="$ROOT/../TMB/scripts/select-vaapi-device.sh"
[[ -f $GPU_HELPER ]] || die 'shared GPU capability helper is missing'
source "$GPU_HELPER"
if [[ -n ${TMV_VAAPI_DEVICE:-${TMS_VAAPI_DEVICE:-}} ]]; then
  VAAPI_DEVICE=${TMV_VAAPI_DEVICE:-$TMS_VAAPI_DEVICE}
else
  tmos_select_vaapi_device || die 'no accessible AMD or Intel VA-API render node was found'
  VAAPI_DEVICE=$TMOS_VAAPI_DEVICE
  export LIBVA_DRIVER_NAME=$TMOS_VAAPI_DRIVER
fi
DATA="${TMV_DATA_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/tmv}"
mkdir -p "$DATA/logs"
VAAPI_LOG="$DATA/logs/vaapi-probe.log"
if ffmpeg -hide_banner -loglevel error -vaapi_device "$VAAPI_DEVICE" \
  -f lavfi -i 'color=c=black:s=256x256:r=1' -vf 'format=nv12,hwupload' \
  -frames:v 1 -c:v h264_vaapi -f null - >>"$VAAPI_LOG" 2>&1; then
  :
else
  probe_exit=$?
  printf 'TMV VA-API probe failed: device=%s exit=%s time=%s\n' "$VAAPI_DEVICE" "$probe_exit" "$(date --iso-8601=seconds)" >>"$VAAPI_LOG"
  die "H.264 hardware encoding is unavailable on $VAAPI_DEVICE; see $VAAPI_LOG"
fi
export TMV_VAAPI_DEVICE="$VAAPI_DEVICE"
health(){ node -e 'fetch(process.argv[1],{signal:AbortSignal.timeout(700)}).then(async r=>{if(!r.ok)process.exit(1);const d=await r.json();process.exit(d.ok&&d.app==="tmv"?0:1)},()=>process.exit(1))' "$BASE/api/health"; }
systemd_status=0
tmos_ensure_systemd_server tmv "$BASE/api/health" || systemd_status=$?
((systemd_status == 1)) && die 'TMV server unit exists but did not become ready'
PID=''
if ! health; then
  PORT="$PORT" TMV_DATA_DIR="$DATA" node "$ROOT/server.js" 9>&- & PID=$!
  for _ in $(seq 1 200); do health && break; kill -0 "$PID" 2>/dev/null || die 'TMV media server stopped before it became ready'; sleep .1; done
  health || die "TMV server did not start on $BASE"
fi
exec "$APP" 9>&-
