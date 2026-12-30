# 效能定義與實測

更新：以下表格為2026-11-21的整合結果。2026-11-24已選用原640模型+半尺寸解碼+in-flight2，
最新比較與數據見[解析度測試](resolution_20261124.md)，不是把320模型的150FPS當成目前運作成績。

以下為此 Pi 5/Hailo-8L/best2.hef 的短測，batch=1，來源1280×720 MJPG、模型640×640。
沒有用廠商其他模型或舊 Python 的成績冒充本專案結果。

|模式|觀察值|限制|
|---|---|---|
|純擷取8秒|約58.5FPS|含啟停開銷，未宣稱1080p60|
|HDMI+NPU+UART echo，in-flight=1，10秒|完整56.9FPS，runtime mean10.81ms，software age18.75ms|364個偵測packet全數echo相符|
|HDMI+NPU，in-flight=2，10秒|完整58.6FPS，runtime10.89ms，software age19.90ms|不同即時場景，不是嚴格同場景A/B|
|OpenCV顯示8秒|完整約56.1FPS，rendered419張|不是物理螢幕延遲|
|C++ runtime-only，in-flight=1，5秒|約83.0FPS，每工作11.35ms|不含擷取/resize/host decoder，含runtime CPU NMS/buffer handling|
|C++ runtime-only，in-flight=4，5秒|約85.2FPS，每工作46.37ms|增加並行數主要增加等待時間|
|hailortcli benchmark，3秒/模式|HW-only85.17FPS，streaming85.17FPS，HW latency9.716ms|短測，使用此3-context HEF|
|最終C++顯示+UART服務，運作48秒時|capture59.90FPS、full59.88FPS、runtime mean11.28ms、software age21.42ms|0錯誤/0各queue drop；週期統計，見service-final.txt|

最終12秒headless+UART echo再驗證：697次推論、411個偵測packet全部echo相符，
完整57.24FPS，runtime10.80ms、software age18.92ms。短測含啟停時間，與持續服務的數值分開呈現。

**目前 HEF 尚未達到 NPU-only 100 FPS。** 不可用1000/HW latency取代實際throughput。
context switching、傳輸與runtime排程也會影響結果。提升效能需要另行profile/重編HEF或調整模型，
不能只增加queue。預設in-flight=1偏向低延遲，也可測2的吞吐量取捨。

## 計數與時間

- capture FPS：成功解碼frame數/elapsed，非CAP_PROP_FPS。
- inference FPS：成功callback總數/elapsed，包含後處理queue覆寫掉的結果。
- full FPS：完成host後處理的結果數/elapsed，rendered另計。
- runtime latency：送交run_async到completion callback，含排隊與CPU NMS。
- software age：V4L2 dequeue後到後處理/選用snapshot/結果enqueue完成，含JPEG解碼與preprocessing。
- mean/p95使用最近512筆；FPS為本輪起跑後平均，包含啟停開銷。
- 週期統計讀取多執行緒counter的近即時快照，瞬間可差一兩個工作；結束報告排空後計數一致。
- capture/result/driver/display/UART的drop或error分開計數。
- benchmark預先準備影像、warmup一次，不開camera/display/UART，不做host YOLO decoder。
- HDMI卡、來源掃描、USB/driver未觀測緩衝及螢幕掃描不在software age中，**不代表物理端到端延遲**。

測試時throttled=0x0，溫度約46°C。長時間熱穩定性與物理端到端延遲尚未驗證。
原始檔在reports/live-inflight1.json、live-inflight2.json、display.json、best2-inflight1.json、
best2-inflight4.json、hailortcli-benchmark.txt。最終版本報告亦保存於reports。
