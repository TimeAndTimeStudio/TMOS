#!/usr/bin/env bash
# Owner: Time And Time Studio
#
# Build TMG from the TMA source in ../TMA, with this project's integration
# overlay applied before Chromium setup. Chromium itself is fetched and
# synchronized by TMA setup on the first build.
#
# Requires Git/depot_tools for a fresh Chromium setup, plus awk, node, curl, ar, and tar.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMG BUILD' "$REPO_ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMG BUILD'
tma_plan_singleton "action-${BASHPID}-build" 'TMG BUILD'
TMA_DIR="$(tmos_app_work_dir "$ROOT")"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }
log() { tma_log "$@"; }

case "${1:-}" in
  "") [[ $# -eq 0 ]] || die "usage: ./build.sh" ;;
  *) die "usage: ./build.sh" ;;
esac
command -v awk >/dev/null 2>&1 || die "missing awk utility"


# --- refresh TMA source from the sibling checkout ---------------------------
log "Preparing TMA from ../TMA"
bash "$ROOT/scripts/prepare_tma_source.sh"
[[ -d "$TMA_DIR/tma" && -x "$TMA_DIR/build.sh" ]] || die "TMA source is missing at $TMA_DIR"
for source in tma/browser/tma_network_allowlist.cc tma/browser/tma_spotify_login_filter.cc tma/browser/tma_content_client.cc; do
  [[ -f "$TMA_DIR/$source" ]] || die "bundled TMA integration is missing: $TMA_DIR/$source"
done

# --- identity: install the TMG tma.conf -------------------------------------
[[ -f "$ROOT/tma.conf" ]] || die "missing $ROOT/tma.conf"
log "Installing the TMG tma.conf (app_name/app_id)"
cp "$ROOT/tma.conf" "$TMA_DIR/tma.conf"

# --- audio and playback support --------------------------------------------
# Set the Chromium build flags used by Spotify and web audio. The source
# already includes CDM registration; Chrome supplies the CDM binary below.
SETUP="$TMA_DIR/scripts/setup_chromium.sh"
PKG="$TMA_DIR/scripts/package_tma.sh"
log "Enabling audio output, AAC decoding, Widevine and Brotli (video decoders stay off)"
sed -i \
  -e 's/^use_pulseaudio = false$/use_pulseaudio = true/' \
  -e 's/^media_use_symphonia = false$/media_use_symphonia = true/' \
  -e 's/^enable_widevine = false$/enable_widevine = true/' \
  -e 's/^enable_library_cdms = false$/enable_library_cdms = true/' \
  -e 's/^media_use_ffmpeg = false$/media_use_ffmpeg = true/' \
  -e 's/^disable_brotli_filter = true$/disable_brotli_filter = false/' \
  "$SETUP"
grep -qx 'use_pulseaudio = true' "$SETUP" || die "failed to flip use_pulseaudio in $SETUP"
grep -qx 'media_use_symphonia = true' "$SETUP" || die "failed to flip media_use_symphonia in $SETUP"
grep -qx 'enable_widevine = true' "$SETUP" || die "failed to flip enable_widevine in $SETUP"
grep -qx 'enable_library_cdms = true' "$SETUP" || die "failed to flip enable_library_cdms in $SETUP"
grep -qx 'media_use_ffmpeg = true' "$SETUP" || die "failed to enable AAC decoding in $SETUP"
grep -qx 'disable_brotli_filter = false' "$SETUP" || die "failed to enable Brotli in $SETUP"
if ! grep -qx 'ffmpeg_branding = "Chrome"' "$SETUP"; then
  sed -i '/^media_use_ffmpeg = true$/a ffmpeg_branding = "Chrome"\nenable_ffmpeg_video_decoders = false' "$SETUP"
fi
# proprietary_codecs is not in the template at all (it defaults off for
# non-Chrome-branded builds), so it is added beside the Widevine line rather
# than flipped.
if ! grep -qx 'proprietary_codecs = true' "$SETUP"; then
  sed -i '/^enable_widevine = true$/a proprietary_codecs = true' "$SETUP"
fi
grep -qx 'proprietary_codecs = true' "$SETUP" || die "failed to add proprietary_codecs to $SETUP"
if ! grep -q '^  libwidevinecdm\.so' "$PKG"; then
  sed -i '/^  libvulkan\.so\.1[[:space:]]*# the Vulkan loader$/a\  libwidevinecdm.so        # Widevine CDM — Spotify decrypts with it\n  manifest.json            # the CDM'"'"'s capabilities — registration reads it' "$PKG"
fi
grep -q '^  libwidevinecdm\.so' "$PKG" || die "failed to add libwidevinecdm.so to $PKG"
grep -q '^  manifest\.json' "$PKG" || die "failed to add manifest.json to $PKG"
# Bundled TMA already contains Widevine registration, Spotify UI filtering, and the network allowlist.

# --- build + pack -------------------------------------------------------------
CHROMIUM_SRC="${CHROMIUM_SRC:-$HOME/chromium/src}"
TMA_OUT="${TMA_OUT:-$CHROMIUM_SRC/out/Default}"
export CHROMIUM_SRC TMA_OUT
log "Running TMA's one-command build (deps, setup, compile, package)"
node "$TMA_DIR/scripts/enable_single_instance.cjs"
"$TMA_DIR/build.sh"
log "Packing (pack.sh)"
"$ROOT/pack.sh"

VER="$(cat "$ROOT/APP_VERSION")"
printf '\n==> build finished\n'
printf '  app (working build)   %s/tma/build/tmg\n' "$ROOT"
printf '  portable bundle       %s/tmg-%s/\n' "$APP_OUTPUT_DIR" "$VER"
printf '  tarball               %s/tmg-%s.tar.gz\n' "$APP_OUTPUT_DIR" "$VER"
printf '  run it now            %s/tmg-%s/run-tmg.sh\n' "$APP_OUTPUT_DIR" "$VER"
printf '  on another machine    untar, then ./run-tmg.sh\n'
