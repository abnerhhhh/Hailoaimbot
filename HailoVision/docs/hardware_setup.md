# Phase 1：安裝、硬體與權限

**更新：目前 UART 已由使用者完成配置**，serial0→ttyAMA0、GPIO14/15為TXD0/RXD0，
kernel console/getty未占用，strict環境檢查已通過。下方「目前實測」UART段落記錄的是Phase 1當時狀態。
最新結果以 integration_acceptance.md 與 reports/environment-current.txt 為準。

## 本機基線與安裝指令

目前實際目標為 Raspberry Pi 5、Debian/Raspberry Pi OS Bookworm 64-bit aarch64。
2026-11-21 稽核時 Hailo runtime、loaded PCIe driver、device firmware 均為 **4.24.0**。
一般套件可用：

```bash
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential cmake pkg-config libopencv-dev libyaml-cpp-dev \
  v4l-utils pciutils file binutils
```

現有 Pi 不需要重裝 HailoRT。本專案不用 Python binding 或 TAPPAS。
乾淨系統應先查可用套件版本：

```bash
apt-cache policy hailort hailort-pcie-driver hailo-all
dpkg-query -W hailort hailort-pcie-driver
uname -r
ls /lib/modules/"$(uname -r)"/build
```

若套件來源提供相容版本，才安裝對應 Hailo-8/8L ARM64 runtime、同版 PCIe driver 與目前 kernel headers。
不要直接把最新 Hailo-10/15 的 runtime 或 DFC 套到 Hailo-8L。
本專案的驗證版本是 4.24.0；廠商套件檔名與來源依發行版不同，未提供來源時不猜 URL。
使用 [HailoRT 官方 release](https://github.com/hailo-ai/hailort/releases/tag/v4.24.0) 及
[driver 同版 release](https://github.com/hailo-ai/hailort-drivers/releases/tag/v4.24.0) 的相符安裝方式。
不同 kernel 的 DKMS 或 headers 問題需先修復，再驗收；不能用推論程序掩蓋驅動失敗。

```bash
hailortcli --version
cat /sys/module/hailo_pci/version
hailortcli scan
hailortcli fw-control identify
ls -l /dev/hailo0
/sbin/ldconfig -p | grep hailort
find /usr /usr/local -name HailoRTConfig.cmake -o -name infer_model.hpp 2>/dev/null
```

## 攝影機

```bash
v4l2-ctl --list-devices
v4l2-ctl --device /dev/video0 --all
v4l2-ctl --device /dev/video0 --list-formats-ext
ls -l /dev/v4l/by-id /dev/video* 2>/dev/null
id
```

目前擷取卡 USB ID 為 `345f:2109`。同一擷取卡可能有影像與 metadata 兩個 `/dev/video*`；
不能因節點存在就視為可擷取影像。後續 VideoCaptureManager 須驗證 capture capability。
建議使用穩定的 `/dev/v4l/by-id/` 路徑；重新插拔後節點編號可能改變。
MJPG 720p60/1080p60 出現在裝置列舉不等於實測達標，Phase 3 必須量測成功讀到的 frame rate。
已知這張卡先前用 1 個 driver buffer 會明顯降速，參考設定先使用 **2 個 driver buffers**、
應用層 latest-only queue 長度仍為 1。兩層緩衝不可混為一談。

權限不足時，先看節點所屬群組，再視需要執行：

```bash
sudo usermod -aG video,dialout "$USER"
# 登出再登入，接著以 id 驗證新群組；不要 chmod 777。
```

NPU 依安裝套件提供的 udev 規則管理，不假設所有系統都有 hailo 群組。
目前 pi 使用者已有 video、dialout，並可讀寫 /dev/hailo0；這不代表 GPIO UART 路由已就緒。

## Pi 5 的 UART 與 GPIO14/15

### Pi 與 ESP32-S3 接線

![UART 接線。Pi 的 GPIO14 TX 接 ESP32-S3 的 GPIO1 RX，兩板共地。選用回傳線由 ESP32-S3 的 GPIO2 TX 接至 Pi 的 GPIO15 RX。](images/uart-wiring.svg)

| Raspberry Pi 5 | ESP32-S3（mouse2） | 用途 |
| --- | --- | --- |
| GPIO14 / Pin 8 / TX | GPIO1 / RX | 傳送物件框 |
| GND | GND | 共地 |
| GPIO15 / Pin 10 / RX | GPIO2 / TX | 需要回傳資料時才接 |

兩板使用 3.3 V TTL 訊號。只接收物件框時，使用 Pi TX → ESP32-S3 RX 與共地兩條線。

### Phase 1 的初始狀態與設定方法

Phase 1 初測：`/dev/serial0 -> /dev/ttyAMA10`，GPIO14/15 為 none，kernel cmdline 帶有
`console=serial0,115200`。**這不是 Pin 8/10 可直接使用的應用 UART**。
[官方文件](https://www.raspberrypi.com/documentation/computers/configuration.html) 說明 Pi 5 預設 primary UART
在專用三針 debug header。此機 `/boot/firmware/overlays/README` 的 `uart0-pi5` 項目則明載 GPIO14/15。

本輪只檢查，不更改 boot 設定或 reboot。準備實體 UART 測試時依以下順序處理：

1. 備份 `/boot/firmware/config.txt` 與 `/boot/firmware/cmdline.txt`。
2. 確認 overlay 說明，於 config.txt 的 `[all]` 區塊加入 `dtoverlay=uart0-pi5`，不要重複加入。
3. 若將應用資料送入某 UART，移除指向該 UART 的 kernel console 設定及對應 serial-getty。
   `cmdline.txt` 必須維持單行，不能刪除 root= 等開機參數；不要全檔覆蓋。
4. 安排 reboot，之後以實際裝置與 pin mux 輸出確認；通常 GPIO UART 為 `/dev/ttyAMA0`，不能只猜名稱。
5. 後續 `--serial` 明確指定已確認的 GPIO UART。`/dev/serial0` 若仍指向 ttyAMA10，不能用預設值接 Pin 8/10。

```bash
grep -A6 'Name:   uart0-pi5' /boot/firmware/overlays/README
readlink -f /dev/serial0
ls -l /dev/ttyAMA*
pinctrl get 14,15
cat /proc/cmdline
systemctl status serial-getty@ttyAMA0.service serial-getty@ttyAMA10.service --no-pager
```

GPIO14/Pin 8 TX → 接收端 RX；GPIO15/Pin 10 RX ← 接收端 TX；GND 共地。
僅限 **3.3V TTL**，不能直接接 RS-232 或 5V TTL。
尚未確認接收裝置或實體 loopback，因此不能聲稱 UART 電氣傳輸測試通過。
PTY 可測 termios、協定與非阻塞佇列，但不能代替電氣驗證。

## 常見失敗定位

|現象|優先檢查|
|---|---|
|CMake 找不到 HailoRT|headers/dev package、`HailoRT_DIR` 是否指向包含 config 的目錄|
|libhailort not found|`ldd`、`ldconfig -p`、錯誤 LD_LIBRARY_PATH；不要直接加任意舊版 .so|
|driver / firmware mismatch|loaded sysfs driver 版本與 fw-control identify；先查是否需要重開機載入新 driver|
|V4L2 permission denied|群組、ACL、是否已重新登入|
|capture device busy|`fuser /dev/video0`，確認是否有舊 Python/其他攝影程序占用|
|UART 沒收到資料|先查 ttyAMA10/debug 與 GPIO UART 是否混用，再查 pin mux、接線與 console|
|HEF parse failed|檔案雜湊、Hailo-8L target、DFC/HailoRT 相容性；不要改副檔名假裝轉換|
