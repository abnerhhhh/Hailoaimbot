#!/usr/bin/env bash
# Read-only Phase 1 audit. No package changes, pin changes, UART writes or inference.
set -uo pipefail
export LC_ALL=C
# SSH non-login shells on Debian may omit sbin; ldconfig -p is read-only.
export PATH="$PATH:/usr/sbin:/sbin"
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
video=/dev/video0
uart=/dev/serial0
hef="$root/models/best2.hef"
binary="$root/build/hailovision"
strict=0
errors=0
warnings=0
usage() { echo "Usage: $0 [--strict] [--video DEVICE] [--uart DEVICE] [--hef FILE] [--binary FILE]"; }
while (($#)); do
    case "$1" in
        --strict) strict=1; shift ;;
        --video|--uart|--hef|--binary)
            (($# >= 2)) || { usage; exit 2; }
            case "$1" in --video) video=$2;; --uart) uart=$2;; --hef) hef=$2;; --binary) binary=$2;; esac
            shift 2 ;;
        --help|-h) usage; exit 0 ;;
        *) usage; exit 2 ;;
    esac
done
pass() { printf '[PASS] %s\n' "$*"; }
warn() { warnings=$((warnings + 1)); printf '[WARN] %s\n' "$*"; }
fail() { errors=$((errors + 1)); printf '[FAIL] %s\n' "$*"; }
section() { printf '\n=== %s ===\n' "$*"; }
run() {
    local label=$1 output
    shift
    if output=$(timeout 20s "$@" 2>&1); then
        pass "$label"; printf '%s\n' "$output"
    else
        fail "$label"; printf '%s\n' "$output"
    fi
}
access_check() {
    local node=$1
    if [[ -e "$node" ]]; then
        ls -l -- "$node"
        if [[ -r "$node" && -w "$node" ]]; then pass "read/write permission: $node";
        else warn "no read/write permission: $node (check video/dialout/udev; do not chmod 777)"; fi
    else warn "device absent: $node"; fi
}

section 'OS, architecture and identity'
date --iso-8601=seconds
uname -a
cat /etc/os-release
[[ -r /proc/device-tree/model ]] && { tr -d '\0' </proc/device-tree/model; printf '\n'; }
id
printf 'userspace_bits='; getconf LONG_BIT
printf 'dpkg_arch='; dpkg --print-architecture
if [[ $(uname -m) == aarch64 && $(getconf LONG_BIT) == 64 ]]; then pass '64-bit ARM target';
else warn 'not an aarch64 Pi target; host-only build may still work'; fi

section 'Build tools / OpenCV development installation'
for tool in g++ cmake pkg-config file readelf timeout; do
    if command -v "$tool" >/dev/null; then pass "$(command -v "$tool")";
    else fail "missing tool: $tool"; fi
done
command -v g++ >/dev/null && g++ --version | head -1
command -v cmake >/dev/null && cmake --version | head -1
run 'OpenCV pkg-config metadata' pkg-config --modversion opencv4
pkg-config --cflags --libs opencv4 2>/dev/null || true
find /usr/lib /usr/local/lib -name 'OpenCVConfig.cmake' -o -name 'HailoRTConfig.cmake' 2>/dev/null

section 'NPU, driver, runtime, firmware'
access_check /dev/hailo0
driver=''
if [[ -r /sys/module/hailo_pci/version ]]; then
    driver=$(cat /sys/module/hailo_pci/version); pass "loaded hailo_pci=$driver"
else fail 'hailo_pci driver is not loaded'; fi
if command -v lspci >/dev/null; then lspci -nn | grep -i hailo || warn 'no Hailo PCIe device'; fi
runtime=''
firmware=''
if command -v hailortcli >/dev/null; then
    runtime=$(hailortcli --version 2>/dev/null | awk '{print $NF}')
    pass "hailortcli=$runtime"
    run 'Hailo PCIe enumeration' hailortcli scan
    if identity=$(timeout 20s hailortcli fw-control identify 2>&1); then
        pass 'firmware identification'; printf '%s\n' "$identity"
        firmware=$(printf '%s\n' "$identity" | sed -n 's/.*Firmware Version: \([0-9.]*\).*/\1/p')
        if ! printf '%s\n' "$identity" | grep -Eq 'Device Architecture: HAILO8(L)?$'; then
            fail 'expected Hailo-8 / Hailo-8L architecture'; fi
    else fail 'firmware identification failed'; printf '%s\n' "$identity"; fi
else fail 'hailortcli missing; install a matched HailoRT/driver release'; fi
if [[ -n "$driver" && -n "$runtime" && -n "$firmware" ]]; then
    if [[ "$driver" == "$runtime" && "$firmware" == "$runtime" ]]; then pass "driver/runtime/firmware agree: $runtime";
    else fail "version mismatch: driver=$driver runtime=$runtime firmware=$firmware"; fi
fi
for header in hailort.hpp infer_model.hpp hef.hpp; do
    if [[ -r "/usr/include/hailo/$header" || -r "/usr/local/include/hailo/$header" ]]; then pass "header: $header";
    else fail "missing C++ header: $header"; fi
done
ldconfig -p 2>/dev/null | grep -E 'libhailort\.so|libstdc\+\+\.so' || fail 'HailoRT/shared C++ runtime not in linker cache'
dpkg-query -W -f='${binary:Package} ${Version}\n' hailort hailort-pcie-driver hailo-all h10-hailort 2>/dev/null || true

section 'Camera enumeration, selected device and permissions'
ls -l /dev/video* 2>/dev/null || warn 'no /dev/video* nodes'
if command -v v4l2-ctl >/dev/null; then
    v4l2-ctl --list-devices || warn 'V4L2 enumeration failed'
    if [[ -c "$video" ]]; then
        run "V4L2 capability: $video" v4l2-ctl --device "$video" --all
        run "formats and advertised intervals: $video" v4l2-ctl --device "$video" --list-formats-ext
    else warn "selected capture device missing: $video"; fi
else warn 'v4l2-ctl missing (install v4l-utils)'; fi
access_check "$video"
printf 'NOTE: advertised 60 FPS is not a measured capture rate; streaming is a later phase.\n'

section 'UART mapping, GPIO mux, console ownership and permissions'
access_check "$uart"
real_uart=$(readlink -f -- "$uart" 2>/dev/null || true)
printf 'selected_uart=%s\nresolved_uart=%s\n' "$uart" "$real_uart"
if [[ "$real_uart" == /dev/ttyAMA10 ]]; then
    warn 'Pi 5 ttyAMA10 is the dedicated DEBUG HEADER UART, not GPIO14/15. Use a verified GPIO UART after uart0-pi5 setup.'
fi
if command -v pinctrl >/dev/null; then
    if pins=$(pinctrl get 14,15 2>&1); then
        printf '%s\n' "$pins"
        if ! printf '%s\n' "$pins" | grep -q TXD || ! printf '%s\n' "$pins" | grep -q RXD; then
            warn 'GPIO14/15 are not muxed as TXD/RXD'; fi
    else warn "cannot read GPIO mux: $pins"; fi
else warn 'pinctrl missing; GPIO14/15 routing unverified'; fi
printf 'kernel_cmdline='; cat /proc/cmdline
uart_name=$(basename -- "${real_uart:-$uart}")
console_names=$uart_name
if [[ $(readlink -f /dev/serial0 2>/dev/null || true) == "$real_uart" ]]; then
    console_names="$console_names|serial0"
fi
if grep -Eq "console=($console_names)(,| )" /proc/cmdline; then
    warn 'selected/default UART is assigned to kernel console; do not transmit application data until console routing is corrected'; fi
if systemctl is-active --quiet "serial-getty@$uart_name.service"; then
    warn "serial-getty@$uart_name.service owns this UART"; fi
printf 'UART WRITE/LOOPBACK TEST: NOT RUN. Electrical receiver/wiring not validated.\n'

section 'HEF metadata and linked native ABI acceptance'
if [[ -r "$hef" ]]; then
    sha256sum -- "$hef"
    command -v hailortcli >/dev/null && run 'HEF tool metadata / target architecture' hailortcli parse-hef "$hef"
else warn "HEF unavailable: $hef; model tests can be skipped for host-only development"; fi
if [[ -x "$binary" ]]; then
    run 'Executable architecture' file "$binary"
    run 'ELF header' readelf -h "$binary"
    if linkage=$(ldd "$binary" 2>&1); then
        printf '%s\n' "$linkage"
        if printf '%s\n' "$linkage" | grep -q 'not found'; then fail 'unresolved runtime shared library';
        else pass 'shared library resolution'; fi
    else fail 'ldd could not inspect executable'; fi
    if [[ -r "$hef" ]]; then run 'Native OpenCV/HailoRT C++ runtime and HEF parse' "$binary" --check-environment --hef "$hef";
    else run 'Native linked runtime (no HEF)' "$binary" --check-environment; fi
else warn "native ABI probe not built: $binary; run scripts/build.sh then repeat this audit"; fi

section 'Summary'
printf 'errors=%d warnings=%d\n' "$errors" "$warnings"
printf 'No inference / camera streaming / UART data transmission was performed.\n'
if ((errors)); then echo 'RESULT=FAIL'; exit 1; fi
if ((warnings)); then
    echo 'RESULT=PASS_WITH_WARNINGS (not all peripherals ready)'
    ((strict)) && exit 1
else echo 'RESULT=PASS'; fi
exit 0
