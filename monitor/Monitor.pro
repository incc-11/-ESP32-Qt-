QT += core gui widgets network charts

TEMPLATE = app
TARGET = Monitor
CONFIG += c++11

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

# 公共协议（common/protocol.h/.cpp）
include(../common/common.pri)

INCLUDEPATH += $$PWD $$PWD/net $$PWD/core $$PWD/model $$PWD/ui

HEADERS += \
    mainwindow.h \
    core/types.h \
    core/deviceregistry.h \
    core/telemetrystore.h \
    net/deviceserver.h \
    net/devicesession.h \
    model/devicetablemodel.h \
    ui/telemetrypanel.h

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    core/deviceregistry.cpp \
    core/telemetrystore.cpp \
    net/deviceserver.cpp \
    net/devicesession.cpp \
    model/devicetablemodel.cpp \
    ui/telemetrypanel.cpp

# 可执行文件统一输出到 <工程根>/bin
DESTDIR = $$PWD/../bin
