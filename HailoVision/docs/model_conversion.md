# Phase 2 計畫與既有轉換來源

**本輪進度**：沿用既有best2.hef，已完成C++模型契約檢查與八張圖的實機對照，
並未重新訓練／量化。HEF target、input/output/quantization/NMS均由本機HailoRT實際查詢。
本文件的轉換步驟作為重現既有產物或未來重編的流程；不把它說成這一輪重新執行過。

Phase 1 不重新訓練或轉換模型。本專案主要部署 **best2.hef**；使用者規格中的
`best160.pt → best160.hef` 作為另一個可重現的轉換案例，不能和 best2 混用設定。

|模型|已保存的實際資訊|
|---|---|
|`best160.pt`|YOLOv8n、160×160、black/sliver；原始 ONNX `[1,6,525]`，opset 11|
|`best.pt`|YOLOv5n、640×640、body；原始 ONNX `[1,25200,6]`，opset 12|

既有 Windows 轉換目錄分別為本專案同層的 `best160_hailo8l_build` 與 `best2_hailo8l_build`。
包含原始模型 metadata、ONNX、解析節點、NMS 設定、校正清單及 HAR。模型尺寸／類別／anchor
必須讀對應 metadata，不可用檔名猜測。

## Ultralytics 直接匯出可行性

截至本次查閱，[官方 Hailo exporter](https://docs.ultralytics.com/integrations/hailo/) 列出標準
YOLOv8/YOLO11/YOLO26 detection 的支援；它仍需在支援的 Linux x86_64 環境安裝 DFC，
並選 `name=hailo8l` 與代表性 `data`。不是只裝 Ultralytics 就能在 Pi 編譯 HEF。
best160 的 YOLOv8 架構可評估此路徑；既有 GPU venv 的實際 exporter 版本仍須確認，
不能因最新版文件支援就認定已安裝版本支援。
best2 是 legacy YOLOv5 checkpoint，不在此直接路徑列出的 model families 中；
應保留已驗證的 YOLOv5 source → ONNX → DFC 方式，不強行交給新版 YOLO loader。

## 備用／可控的 DFC 流程

1. **盤點**：計算 checkpoint SHA256，使用匹配來源程式載入模型，記錄架構、stride、
   類別、anchors、輸入尺寸、raw heads 與 ONNX opset。用固定測試圖比對 PT/ONNX 數值與框。
2. **ONNX 解析**：DFC 3.34.0，`ClientRunner(hw_arch="hailo8l")`。Hailo-8 才改用 `hailo8`。
   依實際 graph 的 conv nodes 截取 YOLO heads，保留 parsed HAR；不得套用其他模型的 node 名稱。
3. **模型腳本**：嵌入 RGB `/255` normalization；依架構指定 sigmoid／decoder；
   best2 採實際 anchors/strides 的 YOLOv5 NMS，best160 採 YOLOv8 regression/classification heads。
   記錄 NMS engine、confidence floor、IoU、class count、max proposals。
4. **INT8 校正**：使用代表性 train split 圖片，保留完整清單、seed、RGB/letterbox 設定；
   held-out 測試不可混入校正。未取得原始訓練資料時明確標示替代資料與準確率限制。
5. **最佳化／編譯**：保留 model script、NMS JSON、quantized HAR、compiled HAR、HEF、日誌與 SHA256。
   GPU 加速最佳化，但編譯為離線開發步驟；部署程式不含 Python。
6. **靜態驗收**：HEF target=HAILO8L；本專案 `--check-environment --hef` 讀取真實 stream format、shape、quantization、NMS shape。
   metadata 能解析不代表 NPU 已成功執行；版本相容性還須以實機測試證明。
7. **數值驗收**：PT/ONNX → full precision decoder → quantized emulator → Pi NPU；
   分開比較框 IoU、score、counts、門檻附近的差異與完整精度評估。不把 smoke test 當作 mAP。

已保存的 best2 使用 DFC 3.34.0，已在 HailoRT/driver/firmware 4.24.0 上執行；這是該模型既有結果，
不是任意 DFC/RT 版本的相容承諾。之後更換版本或重編 HEF 時需重新測試。
best2 的已知低信心差異與校正資料限制見 `models/best2.json`、`models/README.md`。

若不支援某個算子或 head，應保存錯誤、確認是否能於允許的邊界截斷並在 CPU 解碼；
無正確 decoder 或 unsupported task 時停止部署。不能對 raw tensors 猜測 shape 或重複跑已內建的 NMS。
