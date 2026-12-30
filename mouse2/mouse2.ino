
#include <Arduino.h>
#include <math.h>
#include <string.h>
#include "USB.h"
#include "USBHIDMouse.h"

USBHIDMouse Mouse;
HardwareSerial PiUART(1);

// UART
#define UART_RX 1
#define UART_TX 2
#define UART_BAUD 115200

// 畫面大小
const float SCREEN_WIDTH  = 1280.0f;
const float SCREEN_HEIGHT = 720.0f;

// 畫面中心
const float CENTER_X = SCREEN_WIDTH / 2.0f;
const float CENTER_Y = SCREEN_HEIGHT / 2.0f;

// 控制參數
const float KP = 0.12f;
const int MAX_STEP = 30;

// ===== 動態最低位移 =====
const int MIN_STEP_LOW = 4;
const int MIN_STEP_HIGH = 25;

const float MIN_STEP_SCALE_X = 0.05f;
const float MIN_STEP_SCALE_Y = 0.05f;

// 控制間隔
const uint32_t CONTROL_INTERVAL = 0;

// 往框內多移動一小段
const float ENTRY_MARGIN = 12.0f;

// 小框為原始框的 80%
const float BOX_SCALE = 0.1f;

// 滑鼠方向
const int X_SIGN = 1;
const int Y_SIGN = 1;

// UART 接收緩衝區
char rxBuffer[80];
char latestLine[80];

size_t rxIndex = 0;
bool overflow = false;
bool hasNewLine = false;

// 控制時間
uint32_t lastControl = 0;
uint32_t lastValidFrame = 0;

// 目標逾時
const uint32_t TARGET_TIMEOUT = 50;

// 目標與按鍵狀態
bool hasTarget = false;
bool leftHeld = false;

// 設定左鍵狀態
void setLeftButton(bool pressed) {
    if (pressed == leftHeld) {
        return;
    }

    if (pressed) {
        Mouse.press(MOUSE_LEFT);
    } else {
        Mouse.release(MOUSE_LEFT);
    }

    leftHeld = pressed;
}

// 沒有目標
void clearTarget() {
    hasTarget = false;
    setLeftButton(false);
}

// ===== 計算動態最低位移 =====
int calculateMinStep(float boxSize, float scale) {
    int step = (int)roundf(boxSize * scale);

    return constrain(
        step,
        MIN_STEP_LOW,
        min(MIN_STEP_HIGH, MAX_STEP)
    );
}

// 計算單軸移動量
int calculateMove(
    float error,
    bool useMinStep,
    int minStep
) {
    if (error == 0.0f) {
        return 0;
    }

    int step = (int)roundf(fabsf(error) * KP);

    if (useMinStep) {
        // 原始大框外：動態最低位移
        step = constrain(step, minStep, MAX_STEP);
    } else {
        // 原始大框內：允許小幅移動
        step = constrain(step, 1, MAX_STEP);
    }

    return error > 0.0f ? step : -step;
}

// 處理目標資料
// 有目標：x1,x2,y1,y2
// 無目標：NONE
void processDetection(const char* line) {

    if (strcmp(line, "NONE") == 0) {
        clearTarget();
        return;
    }

    float x1, x2, y1, y2;

    int count = sscanf(
        line,
        " %f , %f , %f , %f",
        &x1, &x2, &y1, &y2
    );

    // 檢查資料格式
    if (count != 4) {
        clearTarget();
        return;
    }

    if (!isfinite(x1) || !isfinite(x2) ||
        !isfinite(y1) || !isfinite(y2)) {
        clearTarget();
        return;
    }

    if (x1 < 0.0f || x2 > SCREEN_WIDTH ||
        y1 < 0.0f || y2 > SCREEN_HEIGHT ||
        x1 >= x2 || y1 >= y2) {
        clearTarget();
        return;
    }

    hasTarget = true;
    lastValidFrame = millis();

    // ===== 原始框大小 =====
    float boxWidth = x2 - x1;
    float boxHeight = y2 - y1;

    // 分別計算 X、Y 軸動態最低位移
    int minStepX = calculateMinStep(
        boxWidth, MIN_STEP_SCALE_X
    );

    int minStepY = calculateMinStep(
        boxHeight, MIN_STEP_SCALE_Y
    );

    // ===== 原始大框判斷 =====
    bool insideBigBox =
    CENTER_X >= x1 && CENTER_X <= x2 &&
    CENTER_Y >= y1 && CENTER_Y <= y2;

// 大框內按住左鍵，大框外放開
setLeftButton(insideBigBox);

// 大框外才啟用動態最低位移
bool useMinStep = !insideBigBox;

    // ===== 縮小 Bounding Box =====
    float cx = (x1 + x2) / 2.0f;
    float cy = (y1 + y2) / 2.0f;

    float halfW = boxWidth * BOX_SCALE / 2.0f;
    float halfH = boxHeight * BOX_SCALE / 2.0f;

    x1 = cx - halfW;
    x2 = cx + halfW;
    y1 = cy - halfH;
    y2 = cy + halfH;

    // 判斷是否進入小框
    bool insideX =
        CENTER_X >= x1 && CENTER_X <= x2;

    bool insideY =
        CENTER_Y >= y1 && CENTER_Y <= y2;

    if (insideX && insideY) {

        return;
    }




    // ===== 計算誤差 =====
    float errorX = 0.0f;
    float errorY = 0.0f;

    float marginX = fminf(
        ENTRY_MARGIN,
        (x2 - x1) * 0.25f
    );

    float marginY = fminf(
        ENTRY_MARGIN,
        (y2 - y1) * 0.25f
    );

    // X 軸
    if (CENTER_X < x1) {
        errorX = (x1 + marginX) - CENTER_X;
    } else if (CENTER_X > x2) {
        errorX = (x2 - marginX) - CENTER_X;
    }

    // Y 軸
    if (CENTER_Y < y1) {
        errorY = (y1 + marginY) - CENTER_Y;
    } else if (CENTER_Y > y2) {
        errorY = (y2 - marginY) - CENTER_Y;
    }

    // ===== 動態 P 控制器 =====
    int moveX = calculateMove(
        errorX, useMinStep, minStepX
    );

    int moveY = calculateMove(
        errorY, useMinStep, minStepY
    );

    moveX *= X_SIGN;
    moveY *= Y_SIGN;

    // USB HID 移動
    if (moveX != 0 || moveY != 0) {
        Mouse.move(moveX, moveY);
    }

    // 除錯輸出
    Serial.printf(
        "Size[%.1f %.1f] "
        "Min[%d %d] "
        "Mode[%s] "
        "Error[%.1f %.1f] "
        "Move[%d %d]\n",
        boxWidth, boxHeight,
        minStepX, minStepY,
        useMinStep ? "DYNAMIC" : "NORMAL",
        errorX, errorY,
        moveX, moveY
    );
}

// 持續接收 UART，只保留最新完整資料
void readUART() {
    while (PiUART.available()) {

        char c = (char)PiUART.read();

        if (c == '\r') {
            continue;
        }

        if (c == '\n') {

            if (!overflow && rxIndex > 0) {
                rxBuffer[rxIndex] = '\0';

                strcpy(latestLine, rxBuffer);
                hasNewLine = true;
            }

            rxIndex = 0;
            overflow = false;

        } else if (!overflow) {

            if (rxIndex < sizeof(rxBuffer) - 1) {
                rxBuffer[rxIndex++] = c;
            } else {
                rxIndex = 0;
                overflow = true;
            }
        }
    }
}

void setup() {
    Serial.begin(115200);

    PiUART.begin(
        UART_BAUD,
        SERIAL_8N1,
        UART_RX,
        UART_TX
    );

    Mouse.begin();
    USB.begin();

    Serial.println("YOLO BOX TRACKING READY");
}

void loop() {
    readUART();

    uint32_t now = millis();

    if (now - lastControl >= CONTROL_INTERVAL) {
        lastControl = now;

        if (hasNewLine) {
            hasNewLine = false;



            processDetection(latestLine);


    }

    // 通訊中斷或沒有有效目標
    if (hasTarget &&
        millis() - lastValidFrame >= TARGET_TIMEOUT) {
        clearTarget();
    }
}}
