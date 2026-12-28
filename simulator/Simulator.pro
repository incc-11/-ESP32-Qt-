QT += core gui widgets network

TEMPLATE = app
TARGET = Simulator
CONFIG += c++11

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

# 公共协议（common/protocol.h/.cpp + linebuffer.h），与 Monitor 用同一份
include(../common/common.pri)

INCLUDEPATH += $$PWD

HEADERS += \
    simwindow.h \
    nodesim.h

SOURCES += \
    main.cpp \
    simwindow.cpp \
    nodesim.cpp

# 可执行文件统一输出到 <工程根>/bin，与 Monitor.exe 同目录，方便演示时一键启动
DESTDIR = $$PWD/../bin
