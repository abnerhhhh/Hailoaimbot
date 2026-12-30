# 模型與輸入契約

本次部署使用 **best2.hef**，不改名成 best160.hef。

|項目|目前已保存的 best2 轉換產物|
|---|---|
|來源|`best.pt`|
|架構|YOLOv5n，`body` 單類別|
|HEF SHA256|`98b74fc35aa80e7abaf2f3c234a5a44757f6eebf903ebcb94a8b4e98b84eff9f`|
|目標|Hailo-8L；DFC 3.34.0|
|輸入|640×640 RGB UINT8，NHWC；/255 normalization 已編進 HEF|
|前處理|Letterbox，padding 114；不能再次除以 255|
|後處理|HEF 包含 YOLOv5 CPU NMS；classes=1，最多 100 proposals/class，score floor=0.20、IoU=0.70|
|建議起始 confidence|0.50，仍需依實際資料評估調整|

**不要假設原生 C++ NMS buffer 是 Python 的 `(1,1,5,100)` ndarray。**
這是 Python wrapper 的格式化視圖。Phase 4/5 必須依 InferStream format、frame size、NMS shape
及 HailoRT 4.24 的原生格式解析，對照已知圖片後再開啟 UART。
HailoRT 的 CPU NMS 也是 C++ runtime 的一部分，不需要 Ultralytics Python 常駐。

## 隨儲存庫提供的模型

| HEF | 輸入尺寸 | 用途 | Metadata |
| --- | --- | --- | --- |
| [best2.hef](best2.hef) | 640×640 | `config/config.yaml` 的預設模型 | [best2.json](best2.json) |
| [best2_320.hef](best2_320.hef) | 320×320 | [比較測試](../docs/resolution_20261124.md)，搭配 `config/profile-test320.yaml` | [best2_320.json](best2_320.json) |

從 `HailoVision/` 目錄執行以下指令，可核對兩個 HEF 並檢查預設模型。預期的 SHA-256 列於各模型的 metadata。

```bash
sha256sum models/best2.hef models/best2_320.hef
./build/hailovision --check-environment --hef models/best2.hef
```

`best2.json` 保留先前轉換的 provenance 和實機測試，**不是本專案 C++ pipeline 的測試結果**。
該次校正使用 1,024 張現有遊戲影像，原 checkpoint 的訓練資料不在手邊，未做完整 mAP 評估。
8 張既有測試中的低信心候選，在量化模擬與 NPU 之間有差異；0.50 門檻下的三個高信心目標一致，
仍不能將其解讀為整套資料集精度已通過。

目前原生 C++ 已依真實 metadata 實作 NMS BY CLASS 解碼，並通過八張圖的 NPU 參考比對。
configure 前會設定 runtime confidence/IoU（預設0.50/0.70），HEF原本0.20只是編譯時預設，
不是本程式不可調低的硬限制。不會對NMS結果再執行一次NMS。
