QT += core gui widgets network charts sql

TEMPLATE = app
TARGET = Monitor
CONFIG += c++11

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

# 公共协议（common/protocol.h/.cpp）
include(../common/common.pri)

INCLUDEPATH += $$PWD $$PWD/net $$PWD/core $$PWD/model $$PWD/ui $$PWD/db

HEADERS += \
    mainwindow.h \
    core/types.h \
    core/alarmmanager.h \
    core/commandmanager.h \
    core/deviceregistry.h \
    core/qualitystats.h \
    core/storage.h \
    core/telemetrystore.h \
    db/storageworker.h \
    net/deviceserver.h \
    net/devicesession.h \
    model/alarmtablemodel.h \
    model/commandlogmodel.h \
    model/devicetablemodel.h \
    model/historytablemodel.h \
    model/logtablemodel.h \
    model/qualitytablemodel.h \
    ui/alarmcenterpage.h \
    ui/commlogpage.h \
    ui/devicecontrolpage.h \
    ui/historypage.h \
    ui/telemetrypanel.h

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    core/alarmmanager.cpp \
    core/commandmanager.cpp \
    core/deviceregistry.cpp \
    core/qualitystats.cpp \
    core/storage.cpp \
    core/telemetrystore.cpp \
    db/storageworker.cpp \
    net/deviceserver.cpp \
    net/devicesession.cpp \
    model/alarmtablemodel.cpp \
    model/commandlogmodel.cpp \
    model/devicetablemodel.cpp \
    model/historytablemodel.cpp \
    model/logtablemodel.cpp \
    model/qualitytablemodel.cpp \
    ui/alarmcenterpage.cpp \
    ui/commlogpage.cpp \
    ui/devicecontrolpage.cpp \
    ui/historypage.cpp \
    ui/telemetrypanel.cpp

# 可执行文件统一输出到 <工程根>/bin
DESTDIR = $$PWD/../bin
