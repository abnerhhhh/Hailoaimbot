# Phase 1 實機驗收 — 2026-11-21

目標：`pi@<pi-host>`，目錄 `/home/pi/HailoVision`。
這份結果屬於本次 **C++ Phase 1**；不套用舊 Python 管線的效能成績。

|項目|實際結果|
|---|---|
|硬體／系統|Raspberry Pi 5 Model B Rev 1.1，Bookworm，aarch64/64-bit|
|Kernel|6.12.109+rpt-rpi-2712|
|G++ / CMake|12.2.0 / 3.25.1|
|Hailo 裝置|HAILO8L，PCIe 0001:01:00.0，/dev/hailo0|
|HailoRT / loaded driver / firmware|全部 4.24.0|
|OpenCV headers/runtime|4.6.0 / 4.6.0；C++ 色彩轉換成功|
|Release 編譯|Pi 原生 GCC/G++ C++20 成功|
|NPU backend 組態 CTest|7/7 通過|
|HailoRT 關閉組態 CTest|4/4 通過；ldd 確認沒有 libhailort 依賴|
|HailoRT async API|已安裝 4.24.0 headers 的 compile/link check 通過；未提交推論|
|best2 HEF|C++ metadata 解析通過；SHA256 與原始部署檔相同|
|HEF 輸入|UINT8、NHWC、640×640×3，scale=1、zero_point=0，0..255|
|HEF 輸出|FLOAT32、HAILO NMS BY CLASS，1 class，max/class=100|
|攝影機|/dev/video0 UVC 345f:2109；pi 有權限；MJPG 格式及 advertised intervals 已列出|
|UART|serial0→ttyAMA10/debug，GPIO14/15 未 mux，kernel console 與 getty 使用 ttyAMA10|
|完整環境腳本|0 個 FAIL、4 個 WARN，退出碼 0 / PASS_WITH_WARNINGS|
|strict 環境腳本|因上述 UART 警告正確回傳 1|

## 已驗證與未驗證的邊界

- 未開啟攝影機串流、未讀取 HDMI frames，也未量測 C++ capture FPS。
- 未建立 NPU inference pipeline；官方 HEF／自訂 HEF 的本專案非同步推論尚未實測。
- 未傳送 UART 資料、未更改 GPIO/boot/console 設定、未 reboot。
- 實體 UART 接收裝置、loopback、顯示視窗、多執行緒推論、端到端延遲與 100 FPS 均未驗證。
- 「HailoRT 關閉組態」是在同一台 Pi 編譯，但不連結 libhailort；不是另一台無 NPU 主機的實測。
- HDMI 可以拔除，Phase 1 不依賴影像訊號。後續即時測試需要接回來源。

## 原始證據

- `reports/build-release.txt`：Release configure/build 及 7 個 CTest。
- `reports/build-host-no-npu.txt`：HailoRT 關閉 configure/build 及 4 個 CTest。
- `reports/environment.txt`：完整裝置、格式、版本、權限、ELF/linker 與 HEF 稽核。
- `reports/environment-strict.txt`：同一檢查在 strict 模式的 UART 阻擋證據。
- `reports/hef-metadata.txt`：原生 C++ HEF metadata。

本輪將缺少的 OpenCV C++ 開發套件與 yaml-cpp 開發套件安裝到 Pi。
HailoRT、driver、firmware 沿用現有版本；沒有更換 NPU 軟體堆疊。
