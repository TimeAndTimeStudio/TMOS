#!/usr/bin/env bash
set -euo pipefail

source_url=${TMOS_MESA_GIT_URL:-https://gitlab.freedesktop.org/mesa/mesa.git}
command -v git >/dev/null 2>&1 || { printf 'resolve-mesa-version: git is required.\n' >&2; exit 1; }
tags=
status=0
for attempt in 1 2 3; do
  if tags=$(git -c http.version=HTTP/1.1 ls-remote --tags --refs "$source_url" 'refs/tags/mesa-*'); then
    status=0
    break
  else
    status=$?
  fi
  case $status in 129|130|131|143) exit "$status" ;; esac
  if ((attempt < 3)); then
    delay=$((attempt * 5))
    printf 'resolve-mesa-version: upstream tag lookup failed (attempt %d/3, exit %d); retrying in %ds.\n' \
      "$attempt" "$status" "$delay" >&2
    sleep "$delay" || exit $?
  fi
done
if ((status != 0)); then
  printf 'resolve-mesa-version: cannot read tags from %s after 3 attempts.\n' "$source_url" >&2
  exit "$status"
fi
latest=$(awk -F/ '$NF ~ /^mesa-[0-9]+[.][0-9]+[.][0-9]+$/ { sub(/^mesa-/, "", $NF); print $NF }' <<<"$tags" | sort -V | tail -n 1)
[[ $latest =~ ^[0-9]+[.][0-9]+[.][0-9]+$ ]] || {
  printf 'resolve-mesa-version: upstream has no stable mesa-X.Y.Z release tag.\n' >&2
  exit 1
}
printf 'mesa-%s\n' "$latest"
