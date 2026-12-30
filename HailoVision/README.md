# HailoVision 0.2.2 — 原生 C++20 HDMI / Hailo-8L / UART

Raspberry Pi 5 上直接使用 OpenCV、V4L2、HailoRT 4.24.0 C++ API 與 Linux termios。
推論、顯示、UART 均不需要 Python 常駐，不使用 Ultralytics Python inference。
Pi 專案位於 /home/pi/HailoVision。模型為 best2.hef：YOLOv5n、640×640、body 單類別。

2026-11-24選定設定：原640模型、1280×720 MJPG半尺寸解碼成640×360、in-flight=2，
UART仍用1280×720座標。320模型已測試另存，但依使用者選擇未啟用。
[本輪比較與回復方式](docs/resolution_20261124.md)。

## 預設資料流

![系統架構圖。Pi 從 USB 擷取卡接收 MJPG 影像並執行 Hailo-8L 推論，預覽與 UART 為選用輸出。](docs/images/system-overview.svg)

| 階段 | 使用 `config/config.yaml` 時的規格 |
| --- | --- |
| 擷取 | 要求 1280×720、MJPG、60 FPS |
| 解碼 | 半尺寸 JPEG 解碼，實際影格為 640×360 |
| 模型輸入 | 填邊至 640×640，RGB UINT8 |
| UART 座標 | 換算回原始 1280×720 像素座標，115200 baud，需手動啟用 |

## 編譯與啟動

~~~bash
cd ~/HailoVision
bash scripts/install_dependencies.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
bash scripts/check_environment.sh --strict

# 前景、headless、UART 關閉；Ctrl+C 安全退出
./build/hailovision --config config/config.yaml --no-display --no-uart

# HDMI → NPU → UART，115200 / 8N1
./build/hailovision --config config/config.yaml --serial /dev/serial0 --baud 115200 --no-display

# 在 Pi 桌面的終端看即時辨識視窗
./build/hailovision --config config/config.yaml --serial /dev/serial0 --display
~~~

完整 CLI 也支援以下方式；程式會列出實際協商的攝影機格式：

~~~bash
./build/hailovision --hef models/best2.hef --video /dev/video0 \
  --width 1920 --height 1080 --fps 60 --conf 0.5 \
  --serial /dev/serial0 --baud 115200 --display
~~~

目前實測基線為 **1280×720 MJPG / 60 FPS request**。1080p60 雖在裝置能力中，尚未宣稱本輪實測通過。
config 使用 /dev/v4l/by-id 的穩定路徑，避免重新插拔後 video 編號改變。

## 模組與執行緒

|模組|實作|
|---|---|
|VideoCaptureManager|非阻塞 V4L2 mmap/poll；OpenCV 解碼 MJPG 或轉換 YUYV；影片檔用 VideoCapture|
|Capture queue|有界，預設保留最新一張；driver buffers 與應用 queue 分開設定|
|HailoInferenceEngine|batch=1、有限 in-flight、run_async callback；job 持有 page-aligned buffers 與 bindings|
|YoloPreprocessor|letterbox/padding 114、BGR→RGB、UINT8 或明確指定 FLOAT32 host format|
|YoloPostprocessor|Hailo NMS BY CLASS；raw YOLOv5 需明確 strides/anchors profile|
|Result thread|後處理、類別過濾、原始像素映射、UART enqueue、選用結果記錄|
|SerialManager|termios、非阻塞 fd、獨立 writer、有界 latest packet queue、partial write 與 timeout|
|Display|主執行緒 OpenCV window、box/class/name/confidence/FPS；display queue=1|
|PerformanceMonitor|capture/inference/full/display 計數、最近512筆 latency mean/p95、drop/error|

callback 不做畫圖、後處理或 UART I/O。輸入／輸出 buffers 與 bindings 存活至 callback 完成。
AsyncInferJob 明確 detach，避免析構時意外等待而把程式變回同步。
停止時先停止提交、排空已提交工作，再釋放 capture/UART/NPU。使用 RAII 管理 fd、mmap、threads 和硬體資源。
即使結果被有限 queue 覆寫，callback 的成功數與錯誤仍會記錄。

## 模型契約與限制

- best2：NHWC RGB UINT8 0..255，640×640×3；HEF 已有 /255 normalization，host 不再次除以255。
- HEF 內建的 YOLOv5 CPU NMS 由 HailoRT C++ runtime 執行，本程式不重複 NMS。
- 原生 NMS 是每類 float count + packed boxes，**不是 Python wrapper 的 padded ndarray**。
- 類別數、format、frame bytes、NMS shape 從 HEF 查詢。configure 前設定 runtime score/IoU，預設0.50/0.70。
- 非 NMS 輸出需明確選 raw-yolov5 並提供已驗證的 anchors/strides。未知格式會拒絕。
- raw decoder 有合成 tensor 單元測試；**尚無 raw-head HEF 的 NPU 實測**。YOLOv8 raw DFL、pose、segmentation 未實作。
- --float-input --input-scale 1 代表 host FLOAT32 0..255；其他 scale 僅供已有明確模型契約的情況。
- 八張圖相符是部署比對，不是整套資料集 mAP。[既有模型限制](models/README.md)仍適用。

config/config.yaml 已實際載入，CLI 覆蓋 YAML；從專案根目錄啟動或提供絕對路徑。
目前YAML的decode_reduction=2，僅適用MJPG UVC；改用YUYV或影片檔時需加--decode-reduction 1。
--decode-reduction 1/2/4不改變USB協商尺寸；降採樣後的UART會換算回原capture尺寸。
類別名稱優先取同名 HEF sidecar JSON 的 classes。--classes 0,1 可過濾類別，無效 id 會拒絕。

## 按順序獨立驗收

歷史報告及 `tests/data/heldout-*.png` 由原測試環境保管。步驟 3 要使用原本的八張圖才能和 `reference.json` 比對。步驟 4 和 6 可將圖片路徑替換成自己的測試圖。

測試前先停止背景服務，避免同時占用 camera/NPU：

~~~bash
sudo systemctl stop hailovision hailovision-display best160-hdmi-live

# 1. 純擷取，不使用 NPU/UART
./build/hailovision --capture-only --video /dev/video0 --seconds 10 \
  --no-display --report reports/capture-only.json

# 2. 官方 Hailo-8L HEF，下載驗證固定 SHA256
bash scripts/download_official_model.sh
./build/hailovision --hef models/official-yolov8n.hef --benchmark \
  --seconds 5 --report reports/official-async.json

# 3. best2 八張固定圖，與先前 NPU 參考比對
./build/model_smoke models/best2.hef tests/data tests/data/reference.json

# 4. 有目標的單圖、像素座標與標註圖
./build/hailovision --image tests/data/heldout-1.png --no-uart --no-display \
  --detections reports/image1.jsonl --snapshot reports/image1.png

# 5. 真實 HDMI + UART
./build/hailovision --config config/config.yaml --serial /dev/serial0 \
  --seconds 20 --no-display --report reports/live.json

# 6. 僅在 Pi TX/RX 短接且 ESP32 已斷開時測試
./build/hailovision --uart-loopback --serial /dev/serial0 --baud 115200
./build/hailovision --image tests/data/heldout-1.png --serial /dev/serial0 \
  --uart-verify-echo --no-display

# 7. 吞吐量與官方硬體 benchmark
./build/hailovision --benchmark --seconds 10 --in-flight 1 --report reports/benchmark.json
hailortcli benchmark models/best2.hef --time-to-run 3 --batch-size 1
~~~

其他選項：--frames N、--loop、--fourcc YUYV、--capture-buffers 2、--stats-interval 2（0關閉）、
--uart-max N（0全部）、--help。影片依檔案FPS播放，EOF結束，--loop可重播。
相機 poll 與重連 backoff 可中斷。擷取卡驅動 rebind 測試見 scripts/test_capture_reconnect.sh，
它會短暫中斷指定 USB 345f:2109 的 video interface，勿與正常串流同時執行。

## UART 與 ESP32-S3

目前使用v0.2.1的x1,x2,y1,y2協定，[格式與本次驗收](docs/uart_protocol.md)。

目前 serial0→ttyAMA0，GPIO14/Pin8=TXD0，GPIO15/Pin10=RXD0，console/getty未占用。
已驗證 Pi 自身短接迴路；**ESP32-S3 接收韌體與解析尚未測試**。

~~~text
x1,x2,y1,y2\n
255.2,361.0,260.5,523.7
~~~

x1/x2為物件框的左/右邊界，y1/y2為上/下邊界，皆為原始HDMI畫面的像素座標，保留一位小數。
欄位順序固定為x1,x2,y1,y2；不傳class id、中心點或confidence。
預設每個結果只傳物件框中心距離畫面中心最近的目標（像素歐氏距離），距離相同時選信心度較高者；無目標不送。confidence門檻與NMS仍用於內部篩選，排序在NMS後執行。
全部 bbox 仍可顯示／記錄。UART queue=1，慢速時覆蓋未開始送的舊 packet。
處理 partial write；逾時停用 writer 並記錄錯誤，避免下一行接到截斷資料後面，推論仍可持續。
115200 理論約11.5kB/s，不宜在60FPS下無限制傳送所有物件。
接 ESP32 前先移除短接線：Pi TX→ESP RX、Pi RX←ESP TX、共地，僅3.3V TTL。
正常接收模式不要開 --uart-verify-echo，除非 ESP 韌體會原樣回傳。
協定集中在 SerialManager::encode，可替換為 framed/binary/CRC 格式。

## systemd

~~~bash
sudo cp scripts/hailovision*.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl start hailovision
journalctl -u hailovision -f

# 切換到 Pi 桌面視窗（互斥停止 headless）
sudo systemctl start hailovision-display
# 回到 headless
sudo systemctl start hailovision
# 需要開機啟動時才執行
# sudo systemctl enable hailovision
~~~

兩個 C++ service 互斥，也與舊 Python service 互斥；標準 service 會啟用 UART TX。
display service 使用此機已驗證的 X11 :0/Xauthority，桌面不存在時用 headless。
**本版不提供舊 Python 的8080網頁**；即時顯示使用 Pi 桌面的 OpenCV 視窗。
舊程式與模型保留；停用 C++ service 後可再啟動 best160-hdmi-live 回復。

## 不連結 HailoRT 的獨立組態

~~~bash
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release -DHAILOVISION_WITH_HAILORT=OFF
cmake --build build-host -j4
ctest --test-dir build-host --output-on-failure
./build-host/hailovision --capture-only --video /dev/video0 --seconds 5
./build-host/hailovision --uart-loopback --serial /dev/serial0
~~~

可獨立使用 capture/UART/queue/前後處理測試與效能模組；推論會明確拒絕，沒有假推論。
此組態已在同一台 Pi 通過，且 ldd 無 libhailort 依賴；另一台無 NPU 主機尚未實測。

## 文件

- [環境與UART](docs/hardware_setup.md)
- [模型轉換](docs/model_conversion.md)
- [效能定義與實測](docs/performance.md)
- [整合驗收](docs/integration_acceptance.md)
- [Phase 1歷史驗收](docs/phase1_acceptance.md)

API依據：[4.24.0官方非同步範例](https://github.com/hailo-ai/hailort/blob/v4.24.0/hailort/libhailort/examples/cpp/async_infer_basic_example/async_infer_basic_example.cpp)、
[原生NMS格式](https://github.com/hailo-ai/hailort/blob/v4.24.0/hailort/libhailort/include/hailo/hailort.h)。
