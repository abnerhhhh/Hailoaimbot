#!/usr/bin/env bash
# Controlled uvcvideo interface rebind, NOT a physical cable-unplug claim.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
interface=3-1:1.0
device=/sys/bus/usb/devices/3-1
[[ $(cat "$device/idVendor") == 345f && $(cat "$device/idProduct") == 2109 ]] ||
  { echo 'Unexpected USB device; refusing to rebind' >&2; exit 1; }
[[ $(readlink -f "/sys/bus/usb/devices/$interface/driver") == /sys/bus/usb/drivers/uvcvideo ]] ||
  { echo 'Expected uvcvideo interface not found' >&2; exit 1; }
detached=0
restore() { if ((detached)); then printf '%s' "$interface" | sudo tee /sys/bus/usb/drivers/uvcvideo/bind >/dev/null; fi; }
trap restore EXIT
./build/hailovision --capture-only --video /dev/v4l/by-id/usb-MACROSILICON_2109-video-index0 \
  --seconds 8 --report reports/reconnect.json >reports/reconnect.log 2>&1 &
process=$!
sleep 2
printf '%s' "$interface" | sudo tee /sys/bus/usb/drivers/uvcvideo/unbind >/dev/null
detached=1
sleep 1
restore
detached=0
wait "$process"
grep -q '"reconnects":[1-9]' reports/reconnect.json
cat reports/reconnect.json
