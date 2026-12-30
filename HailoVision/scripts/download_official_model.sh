#!/usr/bin/env bash
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
target="$root/models/official-yolov8n.hef"
expected=90e2cdad2875f23fb436ecdba88b4789de3bd8112cdf6b34beb1c8aa9fd7eed1
if [[ -f "$target" ]]; then
  [[ $(sha256sum "$target" | cut -d' ' -f1) == "$expected" ]] ||
    { echo 'Existing official HEF hash differs; preserving file' >&2; exit 1; }
  exit 0
fi
temporary=$(mktemp "$root/models/official-download.XXXXXX")
trap 'rm -f -- "$temporary"' EXIT
curl -fL --retry 2 --max-time 120 \
  https://hailo-model-zoo.s3.eu-west-2.amazonaws.com/ModelZoo/Compiled/v2.19.0/hailo8l/yolov8n.hef \
  -o "$temporary"
[[ $(sha256sum "$temporary" | cut -d' ' -f1) == "$expected" ]] || { echo 'HEF hash mismatch' >&2; exit 1; }
mv -- "$temporary" "$target"
