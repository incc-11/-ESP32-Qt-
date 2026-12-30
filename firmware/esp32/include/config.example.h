#pragma once

// ============================================================================
// 固件配置示例
//
// 复制本文件为同目录下的 config.h，再按自己的环境修改（config.h 已加入 .gitignore，
// 不会被提交，避免把热点密码写进仓库）。
//
//   cp include/config.example.h include/config.h
//
// 手机热点常见网段：
//   - Android 热点：电脑 IP 常见 192.168.43.x（例如 192.168.43.100）
//   - iPhone 热点：电脑 IP 常见 172.20.10.x
//   - Windows 移动热点：电脑 IP 常见 192.168.137.1
// 在电脑上执行 ipconfig，看「无线局域网适配器」里对应的 IPv4 地址，填到 SERVER_HOST。
// ============================================================================

// 手机热点名称与密码（ESP32-S3 只支持 2.4 GHz 频段，请确认热点是 2.4G）
#define WIFI_SSID "your-hotspot-ssid"
#define WIFI_PASS "your-hotspot-password"

// 运行 Monitor.exe 的电脑在热点下的 IPv4 地址与监听端口（默认 9000）
#define SERVER_HOST "192.168.43.100"
#define SERVER_PORT 9000

// 设备标识：连上后 Monitor 的设备表、控制页、历史库都以它命名
#define DEVICE_ID "esp32-01"
#define FW_VERSION "1.0"

// 首次启动的采样周期（ms，100~10000）；之后可由 Monitor 的 set_sample_period 命令修改
#define DEFAULT_PERIOD_MS 1000
