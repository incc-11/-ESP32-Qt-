QT += core gui widgets network

TEMPLATE = app
TARGET = Monitor
CONFIG += c++11

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

# 公共协议（common/protocol.h/.cpp）
include(../common/common.pri)

INCLUDEPATH += $$PWD $$PWD/net $$PWD/core $$PWD/model

HEADERS += \
    mainwindow.h \
    core/types.h \
    core/deviceregistry.h \
    net/deviceserver.h \
    net/devicesession.h \
    model/devicetablemodel.h

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    core/deviceregistry.cpp \
    net/deviceserver.cpp \
    net/devicesession.cpp \
    model/devicetablemodel.cpp

# 可执行文件统一输出到 <工程根>/bin
DESTDIR = $$PWD/../bin
