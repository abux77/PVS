QT += core gui qml quick quickcontrols2 dbus network

CONFIG += c++17 release
TARGET = pvstest
TEMPLATE = app

LIBS += -lasound

HEADERS += \
    src/backend.h \
    src/filepicker.h \
    src/oledview.h \
    src/portalfilepicker.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/oledview.cpp \
    src/portalfilepicker.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
