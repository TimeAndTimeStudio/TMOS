#!/usr/bin/env bash
# Owner: Time And Time Studio
# td-app-update.sh — refresh app bundles from output/apps with the C server and
# web UI only.  TMA/TMB (the Chromium runtime) is never rebuilt here: its
# packed bundle is reused as-is.
#
# Usage: bash tools/td-app-update.sh [APP...]
#   APP defaults to tmc tmf tmg tml tms tmt tmv (tmb/tma excluded).
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
TMOS_ROOT="$(cd -- "$TD_ROOT/../.." && pwd)"
DATA_ROOT="${TMOS_DATA_ROOT:-$TMOS_ROOT/../TMOS-data}"
VERSIONS="$TMOS_ROOT/config/app-versions.json"
APPS=("$@")
if ((${#APPS[@]} == 0)); then
  APPS=(tmc tmf tmg tml tms tmt tmv)
fi

[[ -s "$VERSIONS" ]] || { echo "td-app-update: missing $VERSIONS" >&2; exit 1; }

for app in "${APPS[@]}"; do
  [[ "$app" == tmb || "$app" == tma ]] && { echo "td-app-update: $app is TMA/TMB, skipped"; continue; }
  ver=$(node -e 'const v=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8"));process.stdout.write(String(v[process.argv[2]]||""))' "$VERSIONS" "$app")
  upper=$(printf '%s' "$app" | tr '[:lower:]' '[:upper:]')
  dist="$DATA_ROOT/output/apps/$upper"
  bundle="$dist/$app-$ver"
  [[ -d "$bundle" ]] || { echo "td-app-update: no bundle for $app ($bundle)"; continue; }

  # 1) C server binary (native backend).
  bin="$TD_ROOT/modules/td-$app/build/td-$app"
  if [[ -x "$bin" ]]; then
    install -m 0755 "$bin" "$bundle/$app"
    echo "td-app-update: $app server updated"
  fi

  # 2) Web UI assets only (never the TMA runtime).
  for dir in web public assets; do
    [[ -d "$TMOS_ROOT/App/$upper/$dir" ]] || continue
    rm -rf "$bundle/$dir"
    cp -a "$TMOS_ROOT/App/$upper/$dir" "$bundle/"
    echo "td-app-update: $app $dir updated"
  done

  # 3) Re-pack with the reused runtime.
  tar -C "$dist" -czf "$dist/$app-$ver.tar.gz" "$app-$ver"
  echo "td-app-update: $app-$ver.tar.gz repacked"
done