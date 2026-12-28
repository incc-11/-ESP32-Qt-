# ESP32 多传感器采集与 Qt 实时监控终端
# 顶层工程：subdirs 管理 monitor（监控终端）与后续的 simulator（设备模拟器）
TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = monitor

# 步骤4 加入设备模拟器后改为：
# SUBDIRS = monitor simulator
# simulator.file = simulator/Simulator.pro
