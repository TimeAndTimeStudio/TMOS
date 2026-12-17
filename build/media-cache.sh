#!/usr/bin/env bash
# Owner: Time And Time Studio
# media-cache.sh — cache verification for host-built media artifacts.
set -Eeuo pipefail
. "$(dirname -- "${BASH_SOURCE[0]}")/media-lock.sh"

media_cache_dir() { printf '%s/%s\n' "$TMOS_MEDIA_CACHE_ROOT" "$1"; }

# The cache is keyed by the lock *and* by the release the RPMs were compiled
# against. Media artifacts must be built for the image target (lock "fedora");
# an artifact linked against another release's LLVM/glibc is a different ABI
# and must never be reused, even when the lock hash matches.
TMOS_MEDIA_BUILD_RELEASE=${TMOS_MEDIA_BUILD_FEDORA:-$(rpm -E '%{fedora}' 2>/dev/null || echo 0)}
[[ $TMOS_MEDIA_BUILD_RELEASE =~ ^[0-9]+$ ]] || TMOS_MEDIA_BUILD_RELEASE=0
export TMOS_MEDIA_BUILD_RELEASE

media_cache_ok() { # component -> 0 when manifest matches lock and hashes verify
  local component=$1 dir manifest
  dir=$(media_cache_dir "$component")
  manifest="$dir/manifest.json"
  [[ -s $manifest ]] || return 1
  grep -Fq "\"lockSha256\": \"$TMOS_MEDIA_LOCK_SHA256\"" "$manifest" || return 1
  grep -Fq "\"buildFedora\": ${TMOS_LOCK_FEDORA:-0}," "$manifest" || return 1
  local name sha
  while IFS=$'\t' read -r name sha; do
    [[ -n $name && -n $sha ]] || continue
    [[ -s $dir/$name ]] || return 1
    [[ $(sha256sum "$dir/$name" | awk '{print $1}') == "$sha" ]] || return 1
  done < <(sed -nE 's/.*"file"[[:space:]]*:[[:space:]]*"([^"]+)"[^}]*"sha256"[[:space:]]*:[[:space:]]*"([a-f0-9]{64})".*/\1\t\2/p' "$manifest")
  return 0
}

media_cache_record() { # component file...
  local component=$1 dir manifest first=1
  shift
  dir=$(media_cache_dir "$component")
  mkdir -p "$dir"
  manifest="$dir/manifest.json"
  {
    printf '{\n  "component": "%s",\n  "lockSha256": "%s",\n  "fedora": %s,\n  "buildFedora": %s,\n  "files": [' \
      "$component" "$TMOS_MEDIA_LOCK_SHA256" "${TMOS_LOCK_FEDORA:-0}" "$TMOS_MEDIA_BUILD_RELEASE"
    for f in "$@"; do
      [[ -s $f ]] || continue
      local name sha dest
      name=$(basename "$f")
      dest="$dir/$name"
      if [[ $(readlink -f -- "$f") != "$(readlink -f -- "$dest" 2>/dev/null)" ]]; then
        cp -a -- "$f" "$dest"
      fi
      sha=$(sha256sum "$dest" | awk '{print $1}')
      (( first )) || printf ','
      printf '\n    {"file": "%s", "sha256": "%s"}' "$name" "$sha"
      first=0
    done
    printf '\n  ]\n}\n'
  } >"$manifest"
  echo "media-cache: recorded $component ($manifest)"
}

media_cache_status() {
  local component
  for component in amd-mesa intel-media intel-mesa ffmpeg; do
    if media_cache_ok "$component"; then
      printf '%-12s cached (%s)\n' "$component" "$(media_cache_dir "$component")"
    else
      printf '%-12s missing/stale\n' "$component"
    fi
  done
}
