#include "display.h"

#include <TFT_eSPI.h>

#include <stdio.h>

namespace {

TFT_eSPI tft;

// 屏幕与布局（竖屏 240x320）
const int kScreenW = 240;
const int kScreenH = 320;
const int kCardX[2] = {8, 124};
const int kCardY[2] = {56, 146};
const int kCardW = 108;
const int kCardH = 84;
const int kFooterLineY[4] = {242, 256, 270, 284};

// 配色（RGB565，在 displayInit 里按主题统一生成）
uint16_t cBg, cCard, cTxt, cMuted, cLine, cAccent;
uint16_t cTemp, cHumi, cLight, cCo2, cOk, cBad, cWarn;

// 变更检测缓存：界面只重绘变化的部分
String g_lastDeviceId;
String g_lastHeadL, g_lastHeadR;
String g_lastVal[4], g_lastSub[4];
String g_lastFoot[4];

// 阈值数字格式：整数省略小数（35 而不是 35.0），非整数保留 1 位小数
String fmtLimit(double v)
{
    char buf[24];
    if (v == (double)(long)v) {
        snprintf(buf, sizeof(buf), "%ld", (long)v);
    } else {
        snprintf(buf, sizeof(buf), "%.1f", v);
    }
    return String(buf);
}

// 清一块区域并画一行文字（datum 用 TFT_eSPI 的 TL_DATUM / TR_DATUM）
void drawLine(int clearX, int clearY, int clearW, int clearH,
              int x, int y, const String &text, uint16_t fg, uint16_t bg,
              uint8_t font, uint8_t datum)
{
    tft.fillRect(clearX, clearY, clearW, clearH, bg);
    tft.setTextDatum(datum);
    tft.setTextColor(fg, bg);
    tft.drawString(text, x, y, font);
    tft.setTextDatum(TL_DATUM);
}

} // namespace

void displayInit()
{
    tft.init();
    tft.setRotation(0);
    tft.setTextWrap(false);
    tft.fillScreen(TFT_BLACK);

    cBg = tft.color565(10, 16, 28);
    cCard = tft.color565(22, 31, 48);
    cTxt = tft.color565(241, 245, 249);
    cMuted = tft.color565(148, 163, 184);
    cLine = tft.color565(45, 58, 82);
    cAccent = tft.color565(56, 189, 248);
    cTemp = tft.color565(251, 146, 60);
    cHumi = tft.color565(96, 165, 250);
    cLight = tft.color565(250, 204, 21);
    cCo2 = tft.color565(52, 211, 153);
    cOk = tft.color565(74, 222, 128);
    cBad = tft.color565(248, 113, 113);
    cWarn = tft.color565(251, 191, 36);

    tft.fillScreen(cBg);

    // 标题栏
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(cAccent, cBg);
    tft.drawString("ESP32-S3 NODE", 8, 6, 2);
    tft.fillRect(0, 26, kScreenW, 1, cLine);

    // 四张指标卡的静态部分（标签 + 单位）
    static const char *labels[4] = {"TEMP", "HUMI", "LIGHT", "CO2"};
    static const char *units[4] = {"C", "%", "lx", "ppm"};
    const uint16_t colors[4] = {cTemp, cHumi, cLight, cCo2};
    for (int i = 0; i < 4; ++i) {
        const int x = kCardX[i % 2];
        const int y = kCardY[i / 2];
        tft.fillRoundRect(x, y, kCardW, kCardH, 8, cCard);
        tft.setTextDatum(TL_DATUM);
        tft.setTextColor(colors[i], cCard);
        tft.drawString(labels[i], x + 10, y + 7, 2);
        tft.setTextDatum(TR_DATUM);
        tft.setTextColor(cMuted, cCard);
        tft.drawString(units[i], x + kCardW - 10, y + 7, 2);
        tft.setTextDatum(TL_DATUM);
    }

    // 页脚分隔线
    tft.fillRect(0, 236, kScreenW, 1, cLine);
}

void displayRefresh(const UiState &s)
{
    // 右上角设备 ID
    if (s.deviceId != g_lastDeviceId) {
        g_lastDeviceId = s.deviceId;
        drawLine(120, 5, 112, 20, 232, 6, s.deviceId, cMuted, cBg, 2, TR_DATUM);
    }

    // 状态行：左 WiFi + IP / 右 TCP
    const String headL = s.wifiConnected ? (String(F("WiFi ")) + s.ip)
                                         : String(F("WiFi connecting.."));
    if (headL != g_lastHeadL) {
        g_lastHeadL = headL;
        drawLine(8, 31, 166, 20, 8, 32, headL, s.wifiConnected ? cOk : cWarn, cBg, 2, TL_DATUM);
    }
    const String headR = s.tcpConnected ? String(F("TCP ON")) : String(F("TCP --"));
    if (headR != g_lastHeadR) {
        g_lastHeadR = headR;
        drawLine(176, 31, 62, 20, 232, 32, headR, s.tcpConnected ? cOk : cMuted, cBg, 2, TR_DATUM);
    }

    // 四张指标卡：数值 + 限值/超限提示
    char vb[4][16];
    char sb[4][24];
    bool over[4];
    snprintf(vb[0], sizeof(vb[0]), "%.1f", s.temp);
    snprintf(vb[1], sizeof(vb[1]), "%.1f", s.humi);
    snprintf(vb[2], sizeof(vb[2]), "%.0f", s.light);
    snprintf(vb[3], sizeof(vb[3]), "%.0f", s.co2);

    over[0] = s.temp > s.tempHigh;
    over[1] = s.humi > s.humiHigh;
    over[2] = false;
    over[3] = s.co2 > s.co2High;

    if (over[0])
        snprintf(sb[0], sizeof(sb[0]), "OVER %s", fmtLimit(s.tempHigh).c_str());
    else
        snprintf(sb[0], sizeof(sb[0]), "lim %s", fmtLimit(s.tempHigh).c_str());
    if (over[1])
        snprintf(sb[1], sizeof(sb[1]), "OVER %s", fmtLimit(s.humiHigh).c_str());
    else
        snprintf(sb[1], sizeof(sb[1]), "lim %s", fmtLimit(s.humiHigh).c_str());
    snprintf(sb[2], sizeof(sb[2]), "ambient");
    if (over[3])
        snprintf(sb[3], sizeof(sb[3]), "OVER %s", fmtLimit(s.co2High).c_str());
    else
        snprintf(sb[3], sizeof(sb[3]), "lim %s", fmtLimit(s.co2High).c_str());

    const uint16_t colors[4] = {cTemp, cHumi, cLight, cCo2};
    for (int i = 0; i < 4; ++i) {
        const int x = kCardX[i % 2];
        const int y = kCardY[i / 2];
        const String valStr(vb[i]);
        const String valKey = valStr + (over[i] ? F("!") : F("."));
        if (valKey != g_lastVal[i]) {
            g_lastVal[i] = valKey;
            drawLine(x + 9, y + 30, kCardW - 18, 29, x + 10, y + 32,
                     valStr, over[i] ? cBad : colors[i], cCard, 4, TL_DATUM);
        }
        const String subStr(sb[i]);
        if (subStr != g_lastSub[i]) {
            g_lastSub[i] = subStr;
            drawLine(x + 9, y + 64, kCardW - 18, 12, x + 10, y + 66,
                     subStr, over[i] ? cBad : cMuted, cCard, 1, TL_DATUM);
        }
    }

    // 页脚四行：序号/周期/ack 数、生效阈值、目标主机与 RSSI、数据来源说明
    char f0[72];
    char f1[72];
    char f2[80];
    char f3[80];
    snprintf(f0, sizeof(f0), "seq %lu  period %dms  ack %lu",
             s.seq, s.periodMs, s.acksOk);
    const String limitT = fmtLimit(s.tempHigh);
    const String limitH = fmtLimit(s.humiHigh);
    const String limitC = fmtLimit(s.co2High);
    snprintf(f1, sizeof(f1), "ALM T>%sC H>%s%% CO2>%s",
             limitT.c_str(), limitH.c_str(), limitC.c_str());
    if (s.wifiConnected)
        snprintf(f2, sizeof(f2), "peer %s:%u  rssi %d",
                 s.serverHost.c_str(), (unsigned)s.serverPort, s.rssi);
    else
        snprintf(f2, sizeof(f2), "peer %s:%u",
                 s.serverHost.c_str(), (unsigned)s.serverPort);
    snprintf(f3, sizeof(f3), "%s",
             s.simulated ? "local UI | sensor feed: simulated"
                         : "local UI | sensor feed: hardware");

    const char *foot[4] = {f0, f1, f2, f3};
    for (int i = 0; i < 4; ++i) {
        const String line(foot[i]);
        if (line != g_lastFoot[i]) {
            g_lastFoot[i] = line;
            drawLine(0, kFooterLineY[i], kScreenW, 12, 8, kFooterLineY[i],
                     line, cMuted, cBg, 1, TL_DATUM);
        }
    }
}
