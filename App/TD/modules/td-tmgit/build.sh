#!/usr/bin/env bash
# Created by TD scaffold. One-command wrapper around tools/module-build.sh.
set -euo pipefail
self="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
exec "$self/../../tools/module-build.sh" "$self" "$@"
