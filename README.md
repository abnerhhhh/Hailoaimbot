# Hailoaimbot

Raspberry Pi 5 透過 HDMI 擷取卡接收畫面，以 Hailo-8L 執行 YOLO 物件偵測，再透過 UART 把物件框送給 ESP32-S3。ESP32-S3 可依據座標輸出 USB HID 滑鼠位移與左鍵操作。

![系統架構圖。來源電腦經 HDMI 擷取卡送畫面至 Raspberry Pi 5；Pi 在 Hailo-8L 上推論，可經 UART 送資料至 ESP32-S3，也可在 Pi 桌面開啟預覽。](HailoVision/docs/images/system-overview.svg)

| 目錄 | 功能 |
| --- | --- |
| [HailoVision](HailoVision/README.md) | C++20 擷取、推論、預覽、UART 與效能統計 |
| [mouse2](mouse2/mouse2.ino) | ESP32-S3 的 UART 接收與 USB HID 韌體 |

## 硬體需求

| 設備 | 用途 |
| --- | --- |
| Raspberry Pi 5 + Hailo-8L | 擷取、前後處理與模型推論，專案驗證版本為 HailoRT 4.24.0 |
| USB UVC HDMI 擷取卡 | 讀取來源電腦的 HDMI 畫面，預設要求 1280×720 MJPG / 60 FPS |
| ESP32-S3 | 啟用滑鼠輸出時，接收 Pi 的 UART 資料並輸出 USB HID |

## Raspberry Pi 5

安裝 HailoRT 4.24.0 與相符的 PCIe 驅動。預設設定使用隨儲存庫提供的 [best2.hef](HailoVision/models/best2.hef)（640×640）與 1280×720 MJPG 擷取。320×320 比較模型的用途和設定見 [模型規格](HailoVision/models/README.md)。換用不同的擷取卡時，請調整 `config/config.yaml` 的 `capture.source`。

~~~bash
cd HailoVision
bash scripts/install_dependencies.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
./build/hailovision --config config/config.yaml --no-display --no-uart
~~~

[硬體與環境](HailoVision/docs/hardware_setup.md) · [模型規格](HailoVision/models/README.md) · [UART 格式](HailoVision/docs/uart_protocol.md)

## ESP32-S3

Windows 上使用 Arduino CLI 與 `esp32:esp32` 板卡套件。以下指令在儲存庫根目錄執行，只編譯韌體。

~~~powershell
.\mouse2\build-fast.ps1
~~~

若 Arduino CLI 未加入 PATH，可用 `-ArduinoCli` 指定執行檔。韌體使用 GPIO1 接收 UART、GPIO2 傳送 UART，速率為 115200 baud。Pi TX 接 ESP32-S3 RX 並共地，使用 3.3 V 邏輯電位。韌體的座標常數對應 1280×720，需與 Pi 的原始擷取解析度相符。

[接線圖與腳位表](HailoVision/docs/hardware_setup.md#pi-5-的-uart-與-gpio1415)

## 測試資料

歷史執行紀錄及固定測試截圖由使用者另外提供。若只有 Linux 主機，可用 `-DHAILOVISION_WITH_HAILORT=OFF` 編譯並執行不使用 NPU 的 CTest。歷史驗收文件記錄了各次測試使用的硬體與資料。
