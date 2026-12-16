#!/usr/bin/env bash
# Owner: Time And Time Studio
# media-lock.sh — read config/media-versions.lock.json into build env vars.
# Sourced by the host media builders. The lock is authoritative; nothing here
# queries upstream or bumps a version.
set -Eeuo pipefail

TMOS_MEDIA_ROOT="${TMOS_MEDIA_ROOT:-$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)}"
TMOS_MEDIA_LOCK="${TMOS_MEDIA_LOCK:-$TMOS_MEDIA_ROOT/config/media-versions.lock.json}"
[[ -s $TMOS_MEDIA_LOCK ]] || { echo "media-lock: missing $TMOS_MEDIA_LOCK" >&2; return 1 2>/dev/null || exit 1; }

TMOS_MEDIA_LOCK_SHA256=$(sha256sum "$TMOS_MEDIA_LOCK" | awk '{print $1}')

media_lock_value() { sed -nE "s/.*\"$1\"[[:space:]]*:[[:space:]]*\"([^\"]+)\".*/\1/p" "$TMOS_MEDIA_LOCK" | head -n1; }

TMOS_LOCK_FEDORA=$(sed -nE 's/.*"fedora"[[:space:]]*:[[:space:]]*([0-9]+).*/\1/p' "$TMOS_MEDIA_LOCK" | head -n1)
TMOS_LOCK_MESA=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(mesa-[^"]+)".*/\1/p' "$TMOS_MEDIA_LOCK" | head -n1)
TMOS_LOCK_GMMLIB=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(intel-gmmlib-[^"]+)".*/\1/p' "$TMOS_MEDIA_LOCK" | head -n1)
TMOS_LOCK_INTEL_MEDIA=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(intel-media-[^"]+)".*/\1/p' "$TMOS_MEDIA_LOCK" | head -n1)
TMOS_LOCK_LIBVA=$(sed -nE 's/.*"version"[[:space:]]*:[[:space:]]*"([0-9.]+)".*/\1/p' "$TMOS_MEDIA_LOCK" | head -n1)
TMOS_LOCK_FFMPEG=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(n[0-9][^"]*)".*/\1/p' "$TMOS_MEDIA_LOCK" | head -n1)

TMOS_MEDIA_CACHE_ROOT="${TMOS_MEDIA_CACHE_ROOT:-$TMOS_MEDIA_ROOT/../TMOS-data/work/media/host-${TMOS_LOCK_FEDORA}}"
export TMOS_MEDIA_ROOT TMOS_MEDIA_LOCK TMOS_MEDIA_LOCK_SHA256 TMOS_MEDIA_CACHE_ROOT
export TMOS_LOCK_FEDORA TMOS_LOCK_MESA TMOS_LOCK_GMMLIB TMOS_LOCK_INTEL_MEDIA TMOS_LOCK_LIBVA TMOS_LOCK_FFMPEG
