#!/usr/bin/env bash
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
binary=${HAILOVISION_BINARY:-"$root/build/hailovision"}
[[ -x "$binary" ]] || { echo "Build first: bash $root/scripts/build.sh" >&2; exit 1; }
cd "$root"
if (($# == 0)); then set -- --config "$root/config/config.yaml"; fi
exec "$binary" "$@"
