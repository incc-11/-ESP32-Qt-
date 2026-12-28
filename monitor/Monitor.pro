QT += core gui widgets network

TEMPLATE = app
TARGET = Monitor
CONFIG += c++11

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

# 公共协议（common/protocol.h/.cpp）
include(../common/common.pri)

INCLUDEPATH += $$PWD $$PWD/net

HEADERS += \
    mainwindow.h \
    net/tcplinereceiver.h

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    net/tcplinereceiver.cpp

# 可执行文件统一输出到 <工程根>/bin
DESTDIR = $$PWD/../bin
