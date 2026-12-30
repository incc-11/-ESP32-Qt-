// ESP32-S3 设备端固件（LCDWiki 2.8inch ESP32-S3 Display，ES3C28P）
//
// 功能：
//   1. 连接手机 2.4GHz 热点，作为 TCP 客户端连接电脑上的 Monitor.exe（默认端口 9000）
//   2. 按 docs/protocol.md 收发 NDJSON：hello / telemetry / heartbeat / cmd->ack / event(threshold)
//   3. 板载无环境传感器：temp/humi/light/co2 由本固件按与 Qt Simulator 相同的算法模拟生成
//   4. 板载 2.8" 240x320 ILI9341 屏幕显示本地界面（Wi-Fi / TCP 状态、四路数值、阈值、序号）
//
// 配置：复制 include/config.example.h 为 include/config.h，填热点名/密码与电脑 IP（见该文件注释）。

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <ArduinoJson.h>

#include <esp_system.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if defined(__has_include)
#  if __has_include("config.h")
#    include "config.h"
#    define HAVE_CONFIG_H 1
#  endif
#endif
#ifndef HAVE_CONFIG_H
#  include "config.example.h"
#  warning "include/config.h not found; using include/config.example.h placeholders"
#endif

#include "display.h"

namespace {

// ---- 协议与时间常量（与模拟器 NodeSim 一致）----
const uint32_t kHeartbeatMs = 5000;      // 心跳周期：监控端 12 s 收不到有效帧判离线
const uint32_t kRetryDelayMs = 3000;     // TCP 断开/连接失败后 3 s 重连
const uint32_t kWifiRetryMs = 10000;     // Wi-Fi 掉线后重试间隔
const uint32_t kConnectTimeoutMs = 1500; // 单次 TCP 连接超时
const int kMinPeriodMs = 100;
const int kMaxPeriodMs = 10000;
const size_t kMaxLineBytes = 4096;       // 单帧上限（不含换行符）

// 阈值合法范围（与 CommandManager::specs / NodeSim 一致）
const double kMinTempHigh = 0.0, kMaxTempHigh = 80.0;
const double kMinHumiHigh = 20.0, kMaxHumiHigh = 100.0;
const double kMinCo2High = 400.0, kMaxCo2High = 5000.0;

// 节点人设：与模拟器 sim-01（正常设备）一致
const double kTempBase = 24.0;
const double kTempAmp = 2.0;
const double kHumiBase = 55.0;

HardwareSerial g_uart0(0); // UART0：TX=GPIO43 / RX=GPIO44（4P 串口座）
WiFiClient g_client;

// ---- 模拟传感器状态（算法与 simulator/nodesim.cpp 的 stepData 相同）----
double g_temp = 24.0, g_humi = 55.0, g_light = 320.0, g_co2 = 600.0;
double g_tempWalk = 0.0, g_humiWalk = 0.0, g_co2Walk = 0.0, g_phaseSec = 0.0;

// ---- 设备侧协议状态 ----
double g_tempHigh = 35.0, g_humiHigh = 80.0, g_co2High = 1000.0;
int g_periodMs = DEFAULT_PERIOD_MS;
unsigned long g_telSeq = 0, g_hbSeq = 0, g_eventSeq = 0;
bool g_evtTempActive = false, g_evtHumiActive = false, g_evtCo2Active = false;
unsigned long g_telemetrySent = 0, g_acksOk = 0;

// ---- 网络与定时状态 ----
bool g_tcpUp = false;
bool g_ntpStarted = false;
bool g_wifiLogged = false;
uint32_t g_wifiAttemptMs = 0;
uint32_t g_tcpAttemptMs = 0;
uint32_t g_nextTelemetryMs = 0;
uint32_t g_nextHeartbeatMs = 0;
uint32_t g_lastDisplayMs = 0;
String g_rxLine;
bool g_rxOverflow = false;

// 调试日志同时写到 USB CDC（Type-C）与 UART0（4P 串口座），两种硬件版本都能看到日志
void logMsg(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    Serial.println(buf);
    g_uart0.println(buf);
}

long epochSec()
{
    return (long)time(nullptr);
}

// 光照曲线按本地时间（NTP 同步后）；未同步前按正午处理，取白天亮度
double currentHour()
{
    const time_t t = time(nullptr);
    if (t < 1700000000) {
        return 12.0;
    }
    struct tm tmBuf;
    localtime_r(&t, &tmBuf);
    return tmBuf.tm_hour + tmBuf.tm_min / 60.0;
}

double randUnit()
{
    return (double)esp_random() / 4294967296.0;
}

double clampD(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// 数字格式：整数省略小数（35 而不是 35.0），否则保留 1 位
String fmtNum(double v)
{
    char buf[24];
    const long rounded = lround(v);
    if (v == (double)rounded) {
        snprintf(buf, sizeof(buf), "%ld", rounded);
    } else {
        snprintf(buf, sizeof(buf), "%.1f", v);
    }
    return String(buf);
}

// ---- 模拟数据（对应 NodeSim::initData / stepData）----
void initData()
{
    g_temp = kTempBase + (randUnit() - 0.5) * 0.6;
    g_humi = kHumiBase + (randUnit() - 0.5) * 2.0;
    g_co2 = 600.0 + (randUnit() - 0.5) * 40.0;
    g_light = 300.0;
    g_tempWalk = 0.0;
    g_humiWalk = 0.0;
    g_co2Walk = 0.0;
    g_phaseSec = randUnit() * 120.0; // 相位随机，曲线不机械重复
}

void stepData()
{
    g_phaseSec += g_periodMs / 1000.0;

    // 温度：基线 + 120 s 缓慢正弦 + 阻尼随机游走，限幅 15~45 ℃
    g_tempWalk = clampD(g_tempWalk * 0.98 + (randUnit() - 0.5) * 0.6, -1.5, 1.5);
    g_temp = clampD(kTempBase + kTempAmp * sin(2.0 * PI * g_phaseSec / 120.0) + g_tempWalk, 15.0, 45.0);

    // 湿度：与温度反向变化 + 随机游走，限幅 30~85 %
    const double humiTarget = kHumiBase - (g_temp - kTempBase) * 1.8;
    g_humiWalk = clampD(g_humiWalk * 0.98 + (randUnit() - 0.5) * 1.0, -2.0, 2.0);
    g_humi = clampD(humiTarget + g_humiWalk, 30.0, 85.0);

    // 光照：6:00–18:00 正弦半波，夜间 0~50 lx，限幅 0~1200 lx
    const double hour = currentHour();
    double dayFactor = sin(PI * (hour - 6.0) / 12.0);
    if (dayFactor < 0.0) {
        dayFactor = 0.0;
    }
    g_light = clampD(30.0 + 1150.0 * dayFactor + (randUnit() - 0.5) * 30.0, 0.0, 1200.0);

    // CO2：600 附近缓慢游走，限幅 400~1200 ppm
    g_co2Walk = clampD(g_co2Walk * 0.99 + (randUnit() - 0.5) * 24.0, -60.0, 60.0);
    g_co2 = clampD(600.0 + g_co2Walk, 400.0, 1200.0);
}

// ---- 发送帧 ----
bool sendLine(const String &line)
{
    if (!g_tcpUp || !g_client.connected()) {
        return false;
    }
    const size_t n = g_client.print(line);
    return n == line.length();
}

void sendHello()
{
    char frame[256];
    snprintf(frame, sizeof(frame),
             "{\"type\":\"hello\",\"device_id\":\"%s\",\"fw\":\"%s\","
             "\"sensors\":[\"temp\",\"humi\",\"light\",\"co2\"],\"seq\":1}\n",
             DEVICE_ID, FW_VERSION);
    sendLine(String(frame));
    logMsg("[tcp] hello sent (device_id=%s fw=%s)", DEVICE_ID, FW_VERSION);
}

void sendHeartbeatFrame()
{
    ++g_hbSeq;
    char frame[256];
    snprintf(frame, sizeof(frame),
             "{\"type\":\"heartbeat\",\"device_id\":\"%s\",\"seq\":%lu,\"ts\":%ld}\n",
             DEVICE_ID, g_hbSeq, epochSec());
    sendLine(String(frame));
}

// 阈值事件：先 telemetry 后 event，level 严重余量与监控端规则一致
void sendThresholdEvent(const char *metric, bool active, const char *level, double value, double threshold)
{
    const char *state = active ? "active" : "cleared";
    const char *unit = "ppm";
    const char *name = "CO₂";
    double hysteresis = 50.0;
    if (strcmp(metric, "temp") == 0) {
        unit = "℃";
        name = "温度";
        hysteresis = 0.5;
    } else if (strcmp(metric, "humi") == 0) {
        unit = "%";
        name = "湿度";
        hysteresis = 2.0;
    }

    String msg;
    if (active) {
        msg = String(name) + " " + fmtNum(value) + " " + unit + " 超过上限 "
              + fmtNum(threshold) + " " + unit + "（设备上报）";
    } else {
        msg = String(name) + " " + fmtNum(value) + " " + unit + " 回落至恢复阈值 "
              + fmtNum(threshold - hysteresis) + " " + unit + " 以下（设备上报）";
    }

    ++g_eventSeq;
    char frame[640];
    snprintf(frame, sizeof(frame),
             "{\"type\":\"event\",\"device_id\":\"%s\",\"seq\":%lu,\"ts\":%ld,"
             "\"event\":\"threshold\",\"state\":\"%s\",\"level\":\"%s\",\"metric\":\"%s\","
             "\"value\":%s,\"threshold\":%s,\"msg\":\"%s\"}\n",
             DEVICE_ID, g_eventSeq, epochSec(), state, level, metric,
             fmtNum(value).c_str(), fmtNum(threshold).c_str(), msg.c_str());
    sendLine(String(frame));
    logMsg("[event] threshold %s metric=%s value=%s %s", state, metric,
           fmtNum(value).c_str(), unit);
}

void evalThresholdEvent(const char *metric, double value, double high, double hyst,
                        double critMargin, bool &activeFlag)
{
    if (!activeFlag && value > high) {
        activeFlag = true;
        const char *level = (value >= high + critMargin) ? "critical" : "warning";
        sendThresholdEvent(metric, true, level, value, high);
    } else if (activeFlag && value <= high - hyst) {
        activeFlag = false;
        sendThresholdEvent(metric, false, "warning", value, high);
    }
}

void sendTelemetry()
{
    stepData();

    ++g_telSeq;
    const double tempVal = round(g_temp * 10.0) / 10.0;
    const double humiVal = round(g_humi * 10.0) / 10.0;
    const int lightVal = (int)lround(g_light);
    const int co2Val = (int)lround(g_co2);

    char frame[384];
    snprintf(frame, sizeof(frame),
             "{\"type\":\"telemetry\",\"device_id\":\"%s\",\"seq\":%lu,\"ts\":%ld,"
             "\"payload\":{\"temp\":%.1f,\"humi\":%.1f,\"light\":%d,\"co2\":%d}}\n",
             DEVICE_ID, g_telSeq, epochSec(), tempVal, humiVal, lightVal, co2Val);
    if (!sendLine(String(frame))) {
        logMsg("[tcp] telemetry send failed");
    }
    ++g_telemetrySent;

    // 设备侧阈值事件（与模拟器一致：先遥测后事件）
    evalThresholdEvent("temp", tempVal, g_tempHigh, 0.5, 3.0, g_evtTempActive);
    evalThresholdEvent("humi", humiVal, g_humiHigh, 2.0, 8.0, g_evtHumiActive);
    evalThresholdEvent("co2", (double)co2Val, g_co2High, 50.0, 300.0, g_evtCo2Active);
}

// ---- 命令处理 ----
void applyPeriod(int ms)
{
    g_periodMs = ms < kMinPeriodMs ? kMinPeriodMs : (ms > kMaxPeriodMs ? kMaxPeriodMs : ms);
    g_nextTelemetryMs = millis() + (uint32_t)g_periodMs; // 重新计时，避免旧周期残留
}

void sendAck(const char *cmdId, bool ok, int code, const String &msg)
{
    char frame[512];
    snprintf(frame, sizeof(frame),
             "{\"type\":\"ack\",\"device_id\":\"%s\",\"cmd_id\":\"%s\",\"status\":\"%s\","
             "\"code\":%d,\"msg\":\"%s\",\"ts\":%ld}\n",
             DEVICE_ID, cmdId, ok ? "ok" : "error", code, msg.c_str(), epochSec());
    sendLine(String(frame));
    if (ok) {
        ++g_acksOk;
    }
    logMsg("[cmd] %s -> ack %s code=%d msg=%s", cmdId, ok ? "ok" : "error", code, msg.c_str());
}

bool isNumber(JsonVariant v)
{
    return v.is<int>() || v.is<long>() || v.is<double>() || v.is<float>();
}

void handleLine(const String &line)
{
    if (line.length() == 0) {
        return;
    }

    DynamicJsonDocument doc(4096);
    const DeserializationError err = deserializeJson(doc, line);
    if (err) {
        logMsg("[tcp] ignore unparsable frame: %s", err.c_str());
        return;
    }
    JsonObject root = doc.as<JsonObject>();
    if (root.isNull()) {
        return;
    }
    const char *type = root["type"] | "";
    if (strcmp(type, "cmd") != 0) {
        return; // 设备侧只处理 cmd；收到其它类型按协议违例忽略
    }

    const char *cmdId = root["cmd_id"] | "";
    const char *name = root["name"] | "";
    if (cmdId[0] == '\0' || name[0] == '\0') {
        logMsg("[tcp] ignore cmd without cmd_id/name");
        return;
    }
    JsonObject params = root["params"].as<JsonObject>();

    bool ok = false;
    int code = 0;
    String msg;

    if (strcmp(name, "set_sample_period") == 0) {
        JsonVariant mv = params["ms"];
        const double msd = isNumber(mv) ? mv.as<double>() : -1.0;
        const long msl = lround(msd);
        if (!isNumber(mv) || (double)msl != msd || msl < kMinPeriodMs || msl > kMaxPeriodMs) {
            code = 2;
            msg = "ms 超出范围 100~10000";
        } else {
            ok = true;
            msg = String("sample_period_ms=") + (long)msl;
            applyPeriod((int)msl);
        }
    } else if (strcmp(name, "set_threshold") == 0) {
        JsonVariant tv = params["temp_high"];
        JsonVariant hv = params["humi_high"];
        JsonVariant cv = params["co2_high"];
        if (!isNumber(tv) || !isNumber(hv) || !isNumber(cv)) {
            code = 2;
            msg = "缺少或非法阈值参数（temp_high/humi_high/co2_high 需为数值）";
        } else {
            const double t = tv.as<double>();
            const double h = hv.as<double>();
            const double c = cv.as<double>();
            if (t < kMinTempHigh || t > kMaxTempHigh) {
                code = 2;
                msg = "temp_high 超出范围 0~80";
            } else if (h < kMinHumiHigh || h > kMaxHumiHigh) {
                code = 2;
                msg = "humi_high 超出范围 20~100";
            } else if (c < kMinCo2High || c > kMaxCo2High) {
                code = 2;
                msg = "co2_high 超出范围 400~5000";
            } else {
                g_tempHigh = t;
                g_humiHigh = h;
                g_co2High = c;
                ok = true;
                msg = "temp_high=" + fmtNum(t) + " humi_high=" + fmtNum(h)
                      + " co2_high=" + fmtNum(c);
            }
        }
    } else {
        code = 1;
        msg = String("未知命令：") + name;
    }

    sendAck(cmdId, ok, code, msg);
}

// ---- 接收与连接管理 ----
void processRx()
{
    while (g_client.available() > 0) {
        const int c = g_client.read();
        if (c < 0) {
            break;
        }
        if (c == '\n') {
            const String line = g_rxOverflow ? String() : g_rxLine;
            g_rxLine = "";
            g_rxOverflow = false;
            if (line.length() > 0) {
                handleLine(line);
            }
        } else if (c != '\r') {
            if (g_rxLine.length() < kMaxLineBytes) {
                g_rxLine += (char)c;
            } else {
                g_rxOverflow = true; // 超长帧：丢弃到下一个换行
            }
        }
    }
}

void startSession()
{
    g_tcpUp = true;
    g_rxLine = "";
    g_rxOverflow = false;
    g_telSeq = 0; // 新会话：telemetry 序号从 1 重新开始
    g_hbSeq = 0;
    g_eventSeq = 0;
    g_evtTempActive = false;
    g_evtHumiActive = false;
    g_evtCo2Active = false;

    sendHello();
    const uint32_t now = millis();
    g_nextTelemetryMs = now + (uint32_t)g_periodMs;
    g_nextHeartbeatMs = now + kHeartbeatMs;
    logMsg("[tcp] connected %s:%u, period=%d ms", SERVER_HOST, (unsigned)SERVER_PORT, g_periodMs);
}

void stopSession(const char *why)
{
    if (!g_tcpUp) {
        return;
    }
    g_tcpUp = false;
    g_client.stop();
    g_rxLine = "";
    g_rxOverflow = false;
    logMsg("[tcp] disconnected (%s), retry in %u ms", why, (unsigned)kRetryDelayMs);
}

void ensureWifi(uint32_t now)
{
    if (WiFi.status() == WL_CONNECTED) {
        if (!g_wifiLogged) {
            g_wifiLogged = true;
            logMsg("[wifi] connected ssid=%s ip=%s rssi=%d", WIFI_SSID,
                   WiFi.localIP().toString().c_str(), WiFi.RSSI());
            g_tcpAttemptMs = now - kRetryDelayMs; // 连上后立即尝试 TCP
            if (!g_ntpStarted) {
                g_ntpStarted = true; // NTP 仅用于 ts 与光照昼夜曲线，失败不影响协议
                configTime(8 * 3600, 0, "ntp.aliyun.com", "cn.pool.ntp.org");
            }
        }
        return;
    }

    g_wifiLogged = false;
    if (g_tcpUp) {
        stopSession("wifi lost");
    }
    if (now - g_wifiAttemptMs >= kWifiRetryMs) {
        g_wifiAttemptMs = now;
        logMsg("[wifi] connecting to %s ...", WIFI_SSID);
        WiFi.disconnect();
        WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
}

void serviceTcp(uint32_t now)
{
    if (WiFi.status() != WL_CONNECTED) {
        return;
    }
    if (g_tcpUp && !g_client.connected()) {
        stopSession("peer closed");
    }
    if (!g_tcpUp) {
        if (now - g_tcpAttemptMs >= kRetryDelayMs) {
            g_tcpAttemptMs = now;
            logMsg("[tcp] connecting %s:%u ...", SERVER_HOST, (unsigned)SERVER_PORT);
            if (g_client.connect(SERVER_HOST, SERVER_PORT, kConnectTimeoutMs)) {
                g_client.setNoDelay(true);
                startSession();
            } else {
                g_client.stop();
                logMsg("[tcp] connect failed");
            }
        }
        return;
    }

    processRx();

    if ((int32_t)(now - g_nextTelemetryMs) >= 0) {
        g_nextTelemetryMs = now + (uint32_t)g_periodMs;
        sendTelemetry();
    }
    if ((int32_t)(now - g_nextHeartbeatMs) >= 0) {
        g_nextHeartbeatMs = now + kHeartbeatMs;
        sendHeartbeatFrame();
    }
}

UiState buildUiState()
{
    UiState s;
    s.deviceId = DEVICE_ID;
    s.wifiConnected = (WiFi.status() == WL_CONNECTED);
    if (s.wifiConnected) {
        s.ip = WiFi.localIP().toString();
        s.rssi = WiFi.RSSI();
    }
    s.tcpConnected = g_tcpUp && g_client.connected();
    s.serverHost = SERVER_HOST;
    s.serverPort = SERVER_PORT;
    s.temp = g_temp;
    s.humi = g_humi;
    s.light = g_light;
    s.co2 = g_co2;
    s.tempHigh = g_tempHigh;
    s.humiHigh = g_humiHigh;
    s.co2High = g_co2High;
    s.seq = g_telSeq;
    s.periodMs = g_periodMs;
    s.telemetrySent = g_telemetrySent;
    s.acksOk = g_acksOk;
    s.simulated = true; // 当前固件未接实体传感器，遥测值由本地模拟算法生成
    return s;
}

} // namespace

void setup()
{
    Serial.begin(115200);
    g_uart0.begin(115200, SERIAL_8N1, 44, 43); // 4P 串口座：RX=GPIO44 / TX=GPIO43
    delay(100);

    logMsg("");
    logMsg("[boot] ESP32-S3 node %s fw=%s", DEVICE_ID, FW_VERSION);
    logMsg("[boot] sensors=simulated(temp,humi,light,co2) wifi=%s host=%s:%u",
           WIFI_SSID, SERVER_HOST, (unsigned)SERVER_PORT);

    initData();
    displayInit();

    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    g_wifiAttemptMs = millis();

    displayRefresh(buildUiState());
    g_lastDisplayMs = millis();
}

void loop()
{
    const uint32_t now = millis();
    ensureWifi(now);
    serviceTcp(millis());

    const uint32_t n2 = millis();
    if (n2 - g_lastDisplayMs >= 200) {
        g_lastDisplayMs = n2;
        displayRefresh(buildUiState());
    }
    delay(2);
}
