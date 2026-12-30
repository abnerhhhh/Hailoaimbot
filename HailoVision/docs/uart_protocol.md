# UART protocol — 2026-11-22 / v0.2.1

新格式只有物件框四條邊界，每筆一行，沒有header：

~~~text
x1,x2,y1,y2\n
255.2,361.0,260.5,523.7
~~~

![以原始畫面左上角為原點，x1 和 x2 為物件框左右邊界，y1 和 y2 為上下邊界。](images/uart-bounding-box.svg)

| 順序 | 欄位 | 邊界 | 範例值（像素） |
| --- | --- | --- | ---: |
| 1 | `x1` | 左 | 255.2 |
| 2 | `x2` | 右 | 361.0 |
| 3 | `y1` | 上 | 260.5 |
| 4 | `y2` | 下 | 523.7 |

順序固定為左、右、上、下，均為原始HDMI畫面的像素座標，一位小數。
2026-11-24的半尺寸JPEG解碼會先把bbox換算回1280×720再傳送，格式與座標基準不變。
不傳class id、confidence或中心點。內部confidence/class filtering與畫面標註仍保留。
自2026-11-25起，預設每個結果傳物件框中心距離畫面中心最近的一個物件，使用像素歐氏距離；距離相同時選信心度較高者。排序在confidence/class filtering與NMS後執行，無符合目標不傳，baud仍為115200/8N1。
接收端應以換行分包、用逗號解析四個浮點數；不可沿用舊class_id,cx,cy,confidence的解讀。

## 本次驗收

- PTY讀取實際writer輸出，獨立預期值為100.0,120.0,200.0,240.0換行，
  來源框是x=100,y=200,width=20,height=40，class=2/confidence=.875未被序列化。
- 含NPU與無HailoRT組態分別重新編譯與執行CTest。
- 用固定目標影像經實際NPU與/dev/serial0傳送1個新格式packet，無writer錯誤。
- 這次沒有假設短接線仍在，因此未執行實體echo驗證；sent表示driver傳送成功，不等於ESP32已確認接收。
- 既有headless服務已恢復，顯示服務未被強制開啟。
- 舊整合報告中的echo封包數與20bytes是2026-11-21舊協定的歷史測試，不能當作本次新協定的實體echo結果。

原始紀錄：reports/uart-xyxy-build.txt、uart-xyxy-no-npu-build.txt、uart-xyxy-send.txt。
