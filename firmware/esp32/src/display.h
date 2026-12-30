#ifndef DISPLAY_H
#define DISPLAY_H

#include <Arduino.h>

// 本地显示界面（2.8" 240x320 ILI9341 SPI，TFT_eSPI）
// 界面全部使用 ASCII 文案：TFT_eSPI 内置字体不含中文字形，避免额外字库占用 Flash。
struct UiState {
    String deviceId;
    bool wifiConnected = false;
    int rssi = 0;
    String ip;
    bool tcpConnected = false;
    String serverHost;
    uint16_t serverPort = 0;

    double temp = 0.0;
    double humi = 0.0;
    double light = 0.0;
    double co2 = 0.0;
    double tempHigh = 35.0;
    double humiHigh = 80.0;
    double co2High = 1000.0;

    unsigned long seq = 0;
    int periodMs = 1000;
    unsigned long telemetrySent = 0;
    unsigned long acksOk = 0;
    bool simulated = true;
};

// 初始化屏幕并绘制静态框架（标题、四张指标卡、分隔线）
void displayInit();

// 刷新型界面：只重绘发生变化的文本区域，避免整屏闪烁
void displayRefresh(const UiState &s);

#endif // DISPLAY_H
