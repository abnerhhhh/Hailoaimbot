#!/usr/bin/env bash
# Explicit installation helper. HailoRT/driver/firmware are intentionally managed
# as a matched vendor release; do not silently replace a working NPU installation.
set -euo pipefail
sudo apt-get update
sudo apt-get install -y --no-install-recommends build-essential cmake pkg-config \
    libopencv-dev libyaml-cpp-dev v4l-utils pciutils file binutils
printf '\nHailoRT is not changed. Inspect apt-cache policy hailort hailort-pcie-driver.\n'
printf 'See docs/hardware_setup.md for matched vendor package installation.\n'
