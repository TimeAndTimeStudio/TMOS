#!/usr/bin/env bash
# Owner: Time And Time Studio
# media-version-check.sh — report (and only on request, update) the pinned
# Mesa/Intel/FFmpeg versions used by the host media builds.
#
# The lock file config/media-versions.lock.json is the single source of truth.
# Builds always use the locked versions: a newer upstream tag only produces a
# notice for the owner, never an automatic bump.
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
LOCK="${TMOS_MEDIA_LOCK:-$ROOT/config/media-versions.lock.json}"
[[ -s $LOCK ]] || { echo "media-version-check: missing $LOCK" >&2; exit 2; }

lock_value() { sed -nE "s/.*\"$1\"[[:space:]]*:[[:space:]]*\"([^\"]+)\".*/\1/p" "$LOCK" | head -n1; }
MESA_TAG=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(mesa-[^"]+)".*/\1/p' "$LOCK" | head -n1)
GMMLIB_TAG=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(intel-gmmlib-[^"]+)".*/\1/p' "$LOCK" | head -n1)
IMD_TAG=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(intel-media-[^"]+)".*/\1/p' "$LOCK" | head -n1)
LIBVA_VERSION=$(sed -nE 's/.*"version"[[:space:]]*:[[:space:]]*"([0-9.]+)".*/\1/p' "$LOCK" | head -n1)
FFMPEG_TAG=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(n[0-9][^"]*)".*/\1/p' "$LOCK" | head -n1)
FEDORA=$(sed -nE 's/.*"fedora"[[:space:]]*:[[:space:]]*([0-9]+).*/\1/p' "$LOCK" | head -n1)

upstream_latest() { # repo regex
  local repo=$1 pattern=$2
  timeout --foreground "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}s" \
    git -c http.version=HTTP/1.1 ls-remote --tags --refs "$repo" 2>/dev/null |
    awk -F/ '{print $NF}' | grep -E "$pattern" | sort -V | tail -n1
}

newer=0
check_one() { # name locked upstream
  local name=$1 locked=$2 upstream=$3 status
  if [[ -z $upstream ]]; then
    status='upstream unavailable'
  elif [[ $upstream == "$locked" ]]; then
    status='pinned'
  else
    status='NEWER AVAILABLE (owner must bump)'
    newer=1
  fi
  printf '%-18s %-24s %-24s %s\n' "$name" "${locked:-?}" "${upstream:-?}" "$status"
}

report() {
  printf 'lock: %s (fedora %s)\n' "$LOCK" "${FEDORA:-?}"
  printf '%-18s %-24s %-24s %s\n' component locked upstream status
  check_one mesa "$MESA_TAG" "$(upstream_latest https://gitlab.freedesktop.org/mesa/mesa.git '^mesa-[0-9]+\.[0-9]+\.[0-9]+$')"
  check_one gmmlib "$GMMLIB_TAG" "$(upstream_latest https://github.com/intel/gmmlib.git '^intel-gmmlib-[0-9]+\.[0-9]+\.[0-9]+$')"
  check_one intel-media "$IMD_TAG" "$(upstream_latest https://github.com/intel/media-driver.git '^intel-media-[0-9]+\.[0-9]+\.[0-9]+$')"
  check_one libva "$LIBVA_VERSION" "$(upstream_latest https://github.com/intel/libva.git '^[0-9]+\.[0-9]+\.[0-9]+$')"
  check_one ffmpeg "$FFMPEG_TAG" "$(upstream_latest https://github.com/FFmpeg/FFmpeg.git '^n[0-9]+\.[0-9]+(\.[0-9]+)?$')"
  return "$newer"
}

update_lock() {
  [[ ${TMOS_MEDIA_LOCK_UPDATE:-0} == 1 ]] || {
    echo 'media-version-check: refusing to update; set TMOS_MEDIA_LOCK_UPDATE=1 (owner only)' >&2
    exit 3
  }
  local mesa gmmlib imd libva ffmpeg tmp
  mesa=$(upstream_latest https://gitlab.freedesktop.org/mesa/mesa.git '^mesa-[0-9]+\.[0-9]+\.[0-9]+$')
  gmmlib=$(upstream_latest https://github.com/intel/gmmlib.git '^intel-gmmlib-[0-9]+\.[0-9]+\.[0-9]+$')
  imd=$(upstream_latest https://github.com/intel/media-driver.git '^intel-media-[0-9]+\.[0-9]+\.[0-9]+$')
  libva=$(upstream_latest https://github.com/intel/libva.git '^[0-9]+\.[0-9]+\.[0-9]+$')
  ffmpeg=$(upstream_latest https://github.com/FFmpeg/FFmpeg.git '^n[0-9]+\.[0-9]+(\.[0-9]+)?$')
  [[ -n $mesa && -n $gmmlib && -n $imd && -n $libva && -n $ffmpeg ]] || {
    echo 'media-version-check: cannot resolve every upstream tag; lock unchanged' >&2
    exit 4
  }
  tmp=$(mktemp "$LOCK.XXXXXX")
  sed -E \
    -e "s/(\"mesa\"[^}]*\"tag\"[[:space:]]*:[[:space:]]*\")[^\"]+/\1$mesa/" \
    -e "s/(\"gmmlib\"[^}]*\"tag\"[[:space:]]*:[[:space:]]*\")[^\"]+/\1$gmmlib/" \
    -e "s/(\"intelMediaDriver\"[^}]*\"tag\"[[:space:]]*:[[:space:]]*\")[^\"]+/\1$imd/" \
    -e "s/(\"libva\"[^}]*\"version\"[[:space:]]*:[[:space:]]*\")[^\"]+/\1$libva/" \
    -e "s/(\"ffmpeg\"[^}]*\"tag\"[[:space:]]*:[[:space:]]*\")[^\"]+/\1$ffmpeg/" \
    "$LOCK" >"$tmp"
  mv -- "$tmp" "$LOCK"
  echo "media-version-check: lock updated (mesa $mesa, gmmlib $gmmlib, intel-media $imd, libva $libva, ffmpeg $ffmpeg)"
}

case ${1:-} in
  --update) update_lock ;;
  --strict) report || exit 1 ;;
  ''|--check) report || true ;;
  *) echo "usage: $0 [--check|--strict|--update]" >&2; exit 2 ;;
esac
