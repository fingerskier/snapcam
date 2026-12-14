QT += core gui quick quickcontrols2 testlib multimedia network
CONFIG += c++17 testcase
TARGET = snapcam_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/theme.h ../src/translator.h
SOURCES += snapcam_tests.cpp ../src/backend.cpp ../src/theme.cpp ../src/translator.cpp
