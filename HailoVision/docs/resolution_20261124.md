# 2026-11-24 解析度與FPS實機比較

Pi：Raspberry Pi 5；USB擷取卡345f:2109；原生C++ v0.2.2、HailoRT4.24.0。
使用者最後選擇「辨識細節優先：保留640模型，只降低解碼解析度」。

## 最後套用的設定

- HEF仍是models/best2.hef，輸入640×640，沒有啟用320模型。
- USB仍協商1280×720 MJPG/60FPS；JPEG使用1/2尺寸解碼，實際影格為640×360。
- 維持16:9。這是降低解碼影格尺寸，不是宣稱USB新增了640×360硬體模式。
- batch=1、in-flight=2、capture queue=1、driver buffers=2。
- UART仍為x1,x2,y1,y2換行，一位小數，座標換算回原本1280×720，並非640×360座標。
- 當縮放尺寸相同時，前處理直接引用影像，避免一次不必要的resize/copy。
- 已另存原設定config/config.before-lowres-20261124.yaml。

config/profile-lowdecode640.yaml為選定設定；config/profile-test320.yaml僅供測試，**未啟用**。
裸CLI仍有自己的預設值，請用--config config/config.yaml取得本次選定設定。

## 短測結果

場景為同一電腦的即時HDMI畫面，測試順序與時間不同，不能當作嚴格固定場景的精度或效能A/B。
FPS是實際完成結果數/elapsed，包含啟停開銷。週期統計與結束報告分開呈現。

![三組 1280×720 MJPG 短測的平均軟體延遲。完整解碼與 640 模型為 18.11 ms，選定的半尺寸解碼與 640 模型為 16.12 ms，四分之一尺寸解碼與 320 模型為 9.61 ms。](images/resolution-software-age.svg)

|擷取/解碼|模型輸入|時長|完整FPS|software age mean|
|---|---|---:|---:|---:|
|1280×720 MJPG完整解碼|640|10s|56.81|18.11ms|
|800×600 MJPG|640|10s|59.18|18.06ms|
|720×480 MJPG|640|10s|59.22|16.64ms|
|640×480 MJPG|640|10s|58.60|14.99ms|
|640×480 YUYV|640|8s|55.95|12.69ms|
|1280×720→640×360解碼，in-flight1|640|20s|58.45|16.52ms|
|1280×720→640×360解碼，in-flight2|640|20s|59.72|16.12ms|
|1280×720→320×180解碼|320|15s|59.57|9.61ms|
|640×480 MJPG|320|15s|59.53|9.43ms|

選定配置的持續服務在運作70秒時約59.92FPS，software age約16.23ms，沒有錯誤或queue drop。
8秒含snapshot的短測僅56.67FPS，因此不將最好的單次數值當作持續保證；以實際服務計數觀察穩定性。
software age從V4L2 dequeue後起算，終點包含後處理與UART enqueue，
**不包含HDMI卡/USB先前緩衝，也不是UART最後一個bit送完或物理端到端延遲**。

擷取卡所有列出模式最多60FPS，實際要求120FPS仍協商成60FPS。
因此目前來源不能提供超過60個新影格/秒；減少解碼量主要降低CPU負擔與軟體延遲。
4:3/3:2硬體模式會改變原16:9畫面的比例，故最後不採用640×480硬體輸出。

## 320模型：測試完成但不啟用

- best2_320.hef為同一份凍結YOLOv5n checkpoint的320×320版本，原best2.hef完整保留。
- DFC3.34.0 / Hailo-8L，1024張相同代表性校正影像，保留ONNX與HAR設定。
- ONNX對PyTorch比對通過，全精度Hailo decoder框IoU皆大於0.999。
- 組合FP/quantized GPU context測試沒有完成；改用獨立程序後quantized emulation通過。
- 原生C++純推論短測149.71FPS；官方工具HW-only150.06FPS、streaming150.07FPS、HW latency5.99ms。
- **這不是目前運作模型的FPS，也不是HDMI輸入FPS。**
- 8張固定圖在0.50門檻下，原640模型有3個框，320有4個框；
  保留其中2個原有框、少1個原有框，另增加2個框。沒有ground truth，不能把增加框稱為精度提升。
- 使用者選擇保留辨識細節，因此目前不套用320版本。

320 HEF SHA256：ef9ef71ecc83c8cea80640ac438752dd5a18523c8c6ae91debebc3434c6cb675。
原640 HEF SHA256仍為98b74fc35aa80e7abaf2f3c234a5a44757f6eebf903ebcb94a8b4e98b84eff9f。
320轉換產物保存在本專案同層best2_320_hailo8l_build；不是重新訓練，未做完整mAP評估。

## 驗收與回復

- 含HailoRT的CTest 8/8、無HailoRT組態5/5。
- 原640模型固定八圖回歸通過，3個框mean IoU=1。
- half/quarter decode的UART回原始解析度映射均有獨立預期值測試。
- 實際日誌確認Input640×640、decoded640×360、UART reference1280×720。
- 未假設UART仍短接，不宣稱本輪實體echo/ESP32接收通過。

~~~bash
# 選定配置
cp config/profile-lowdecode640.yaml config/config.yaml
sudo systemctl restart hailovision

# 完全回復本輪之前的設定
cp config/config.before-lowres-20261124.yaml config/config.yaml
sudo systemctl restart hailovision
~~~

原始數據、snapshot與日誌位於reports/resolution-20261124/。
