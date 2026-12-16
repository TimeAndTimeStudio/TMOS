#!/usr/bin/env bash
# Owner: Time And Time Studio
# td-app-strip-node.sh — remove the Node.js runtime/server from packed app
# bundles (decision A: web-UI JavaScript is kept, Node is not).
#
# For every app under TMOS-data/output/apps except TMB/TMA:
#   - delete src/, scripts/, package*.json, node_modules, *.cjs/*.js outside
#     web assets
#   - install the native C server (App/TD/modules/td-<app>) into the bundle
#   - repack the archive
# Usage: bash tools/td-app-strip-node.sh [APP...]
set -euo pipefail
HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
TMOS_ROOT="$(cd -- "$TD_ROOT/../.." && pwd)"
DATA="${TMOS_DATA_ROOT:-$TMOS_ROOT/../TMOS-data}"
VERSIONS="$TMOS_ROOT/config/app-versions.json"
APPS=("$@")
if ((${#APPS[@]} == 0)); then
  APPS=(tmc tmf tmg tml tms tmt tmv)
fi
KEEP_RE='/(web|public|assets|TTS|TME|TSL|portal|patches|bundled-instances|output)/'

for app in "${APPS[@]}"; do
  [[ "$app" == tmb || "$app" == tma ]] && { echo "$app: TMA/TMB kept"; continue; }
  ver=$(node -e 'const v=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8"));process.stdout.write(String(v[process.argv[2]]||""))' "$VERSIONS" "$app")
  upper=$(printf '%s' "$app" | tr '[:lower:]' '[:upper:]')
  dist="$DATA/output/apps/$upper"
  bundle="$dist/$app-$ver"
  [[ -d "$bundle" ]] || { echo "$app: no bundle ($bundle)"; continue; }

  # 1) native C server — never overwrite <app>, which is the TMA runtime
  # (the Chromium content shell with that app's startup URL baked in).
  bin="$TD_ROOT/modules/td-$app/build/td-$app"
  if [[ -x "$bin" ]]; then
    install -m 0755 "$bin" "$bundle/td-$app"
    echo "$app: C server installed as td-$app"
  else
    echo "$app: WARNING no C server build ($bin)"
  fi

  # 2) drop Node runtime/server files, keep web assets
  while IFS= read -r -d '' f; do
    rel="/${f#$bundle/}"
    [[ "$rel" =~ $KEEP_RE ]] && continue
    rm -f -- "$f"
  done < <(find "$bundle" -type f \( -name '*.js' -o -name '*.cjs' -o -name '*.mjs' -o -name 'package.json' -o -name 'package-lock.json' \) -print0)
  rm -rf -- "$bundle/node_modules" "$bundle/src" "$bundle/scripts"
  for launcher in "$bundle"/run-*.sh; do
    [[ -e "$launcher" ]] || continue
    if grep -qE '^[^#]*[[:space:]/]node([[:space:]]|$)' "$launcher"; then
      rm -f -- "$launcher"
      echo "$app: removed node launcher ${launcher##*/}"
    fi
  done

  # 3) repack
  tar -C "$dist" -czf "$dist/$app-$ver.tar.gz" "$app-$ver"
  echo "$app: repacked $app-$ver.tar.gz"
done