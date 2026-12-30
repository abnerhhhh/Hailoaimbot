# C++ 整合驗收 — 2026-11-21

目標：Pi 5 Bookworm aarch64，Hailo-8L，HailoRT/driver/firmware4.24.0，OpenCV4.6.0，GCC12。
專案位置 /home/pi/HailoVision，best2.hef SHA256：
98b74fc35aa80e7abaf2f3c234a5a44757f6eebf903ebcb94a8b4e98b84eff9f。

|項目|結果／證據|
|---|---|
|Release原生編譯|通過；reports/build-cpp-pipeline.txt|
|含HailoRT的CTest|8/8，含packed NMS、raw YOLOv5、RGB/座標、queue關閉、PTY、影片EOF、可中斷重連|
|不連結HailoRT的組態|5/5；另以build-host實測HDMI擷取與實體UART loopback|
|嚴格環境檢查|0 errors / 0 warnings；reports/environment-current.txt|
|官方HEF|官方ModelZoo v2.19 Hailo-8L yolov8n，async完成259次、無錯；reports/official-async.json|
|best2原生async|batch1、in-flight1/2/4皆實測；buffer頁面對齊、callback ownership正常|
|固定八張圖|3個高信心框與前次NPU參考一致，mean IoU=1；reports/model-smoke.txt|
|Pi GPIO14/15物理短接|115200/8N1，20 bytes送出與接收相同|
|真實偵測UART整合|單圖1個packet echo；HDMI十秒364個packet全部相同；reports/live-inflight1.log|
|HDMI+NPU|約57–59FPS，無模型錯誤；見performance.md與原始JSON|
|自動重連|精確對USB345f:2109的uvcvideo interface解除/重新綁定，記錄2次重連後恢復；reports/reconnect.json|
|Pi桌面顯示|實際OpenCV視窗、辨識框body/信心/FPS已觀察；reports/pi-window.png|
|官方benchmark|HW-only85.17FPS、streaming85.17FPS、HW latency9.716ms；尚未100FPS|
|最終UART再驗證|12秒，411個偵測packet全數echo相符；reports/live-final.log|
|最終原生服務|hailovision-display active，NRestarts=0，程序為build/hailovision ELF；舊Python service inactive|
|持續GUI+UART|運作48秒時約59.9FPS，0 errors/queue drops；reports/service-final.txt|
|FLOAT32 host輸入|同一圖片用0..255 FLOAT32與UINT8得到相同box/score；reports/float-input.jsonl|

視窗已調整為960×540、位置20/50，避免原1280×720視窗超出桌面。
最終畫面見reports/pi-window-final.png。服務未設定開機自啟動；需要時可依README enable。

官方HEF來源：
https://hailo-model-zoo.s3.eu-west-2.amazonaws.com/ModelZoo/Compiled/v2.19.0/hailo8l/yolov8n.hef
SHA256：90e2cdad2875f23fb436ecdba88b4789de3bd8112cdf6b34beb1c8aa9fd7eed1。
下載腳本會驗證雜湊；此測試驗證runtime能執行官方模型，不是COCO精度評估。

固定圖位於tests/data，reference.json取自先前同模型的獨立NPU測試結果，
不是由目前C++ decoder即時計算後當作自己的expected。測試是轉換／runtime一致性，非人工ground truth/mAP。

## 明確尚未驗證

- ESP32-S3接收韌體尚未連線，當前是Pi GPIO14/15短接、ESP32斷開。
- raw-head HEF的NPU實測、YOLOv8 raw DFL/pose/segmentation不在已驗證範圍。
- 1080p60持續串流、物理拔USB線、長時間熱穩定性、物理端到端延遲尚未測。
  驅動rebind不能冒充手動拔線測試。
- 完整資料集mAP、不同攝影機／UART裝置／HailoRT版本尚未驗證。

本輪不修改使用者已完成的GPIO boot設定，不重新訓練或重新量化，不刪除舊Python程式與模型。
背景C++ service與舊Python service互斥，避免兩者競爭camera/NPU。
