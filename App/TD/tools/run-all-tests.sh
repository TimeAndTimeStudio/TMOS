#!/usr/bin/env bash
# Owner: Time And Time Studio
# run-all-tests.sh — run every TD module's tests (headless).
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"

total=0
while IFS= read -r dir; do
  bash "$HERE/module-test.sh" "$dir"
  total=$((total + 1))
done < <(find "$TD_ROOT/modules" -mindepth 1 -maxdepth 1 -type d | sort)

printf 'run-all-tests: OK (%d modules)\n' "$total"
