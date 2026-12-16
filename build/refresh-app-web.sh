#!/usr/bin/env bash
# Refresh only the web/public payload inside already-built app archives.
# Native binaries are unchanged; this makes the font/CSS/JS updates reach the
# image without rebuilding every Chromium content_shell app.
# For TML this also replaces src/, because its server runs from that plain-JS
# tree (node src/index.js) rather than from a bundled binary.
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
DATA_ROOT="${TMOS_DATA_ROOT:-$ROOT/../TMOS-data}"
APP_OUTPUT="$DATA_ROOT/output/apps"
VERSIONS="$ROOT/config/app-versions.json"

declare -A SUBDIR=(
  [TMC]=web [TMF]=web [TMG]=public [TML]=web
  [TMS]=web [TMT]=web [TMV]=public
)

apps=("$@")
if ((${#apps[@]} == 0)); then
  apps=(TMC TMF TMG TML TMS TMT TMV)
fi

fail() { printf 'refresh-app-web: %s\n' "$*" >&2; exit 1; }
version_for() {
  node -e 'const v=require(process.argv[1]); const k=process.argv[2]; if(!v[k]) process.exit(3); process.stdout.write(v[k]);' \
    "$VERSIONS" "$1"
}

for app in "${apps[@]}"; do
  [[ -n ${SUBDIR[$app]:-} ]] || fail "unknown app: $app"
  sub=${SUBDIR[$app]}
  version=$(version_for "${app,,}") || fail "no version for $app"
  dist="$APP_OUTPUT/$app"
  archive="$dist/${app,,}-$version.tar.gz"
  [[ -s $archive ]] || fail "archive missing: $archive"
  source="$ROOT/App/$app/$sub"
  [[ -d $source ]] || fail "source missing: $source"

  tmp=$(mktemp -d "$dist/.web-refresh.XXXXXX")
  trap 'rm -rf "$tmp"' EXIT
  tar -xzf "$archive" -C "$tmp"
  mapfile -t tops < <(find "$tmp" -mindepth 1 -maxdepth 1 -type d -printf '%f\n')
  ((${#tops[@]} == 1)) || fail "$app archive must contain exactly one top-level directory"
  top=${tops[0]}

  rm -rf -- "$tmp/$top/$sub"
  cp -a "$source" "$tmp/$top/$sub"
  # TML runs its server from the plain-JS src/ tree inside the archive, so a
  # backend change must replace that tree as well as web/.
  if [[ $app == TML && -d $ROOT/App/TML/src ]]; then
    rm -rf -- "$tmp/$top/src"
    cp -a "$ROOT/App/TML/src" "$tmp/$top/src"
  fi
  tar -C "$tmp" -czf "$archive.tmp" "$top"
  mv -f -- "$archive.tmp" "$archive"
  rm -rf -- "$tmp"
  trap - EXIT

  # Keep the unpacked bundle beside the archive consistent as well.
  if [[ -d $dist/$top ]]; then
    rm -rf -- "$dist/$top/$sub"
    cp -a "$source" "$dist/$top/$sub"
    if [[ $app == TML && -d $ROOT/App/TML/src ]]; then
      rm -rf -- "$dist/$top/src"
      cp -a "$ROOT/App/TML/src" "$dist/$top/src"
    fi
  fi

  printf 'Refreshed %s %s/%s in %s\n' "$app" "$top" "$sub" "$archive"
done

if ((${#apps[@]} == 8)) && [[ -x $ROOT/App/TMT/validate-web-bundle.cjs ]]; then
  node "$ROOT/App/TMT/validate-web-bundle.cjs" --archive \
    "$APP_OUTPUT/TMT/tmt-$(version_for tmt).tar.gz"
fi

# Refresh the restore checksums so they describe the current archives.
if [[ -f $APP_OUTPUT/RESTORED-SHA256SUMS ]]; then
  (
    cd "$APP_OUTPUT"
    : >RESTORED-SHA256SUMS.tmp
    for app in TMB TMC TMF TMG TML TMS TMT TMV; do
      find "$app" -maxdepth 2 -type f -name '*.tar.gz' -print0 |
        sort -z | xargs -0 -r sha256sum >>RESTORED-SHA256SUMS.tmp
    done
    mv -f RESTORED-SHA256SUMS.tmp RESTORED-SHA256SUMS
  )
fi

echo 'App web payloads refreshed.'
