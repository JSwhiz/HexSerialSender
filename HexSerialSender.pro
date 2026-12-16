QT += core gui widgets serialport
CONFIG += c++11
TEMPLATE = app
TARGET = HexSerialSender

SOURCES += main.cpp mainwindow.cpp
HEADERS += mainwindow.h
FORMS += mainwindow.ui

win32-msvc:QMAKE_CXXFLAGS += /utf-8
