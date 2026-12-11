QT += core gui quick quickcontrols2 testlib dbus network
CONFIG += c++17 testcase
TARGET = pvstest_tests
TEMPLATE = app

LIBS += -lasound
INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/filepicker.h ../src/oledview.h ../src/theme.h ../src/translator.h
SOURCES += pvstest_tests.cpp ../src/backend.cpp ../src/oledview.cpp ../src/theme.cpp ../src/translator.cpp
