#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BINARY="$ROOT_DIR/build/modemy-rx"

if [[ ! -x "$BINARY" ]]; then
    "$ROOT_DIR/build.sh"
fi

exec "$BINARY" "$@"
