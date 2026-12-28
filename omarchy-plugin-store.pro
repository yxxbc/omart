TEMPLATE = app
TARGET = omarchy-plugin-store
QT += quick quickcontrols2 network concurrent
CONFIG += c++17
CONFIG -= app_bundle

SOURCES += \
    src/main.cpp \
    src/http.cpp \
    src/catalogmodel.cpp \
    src/catalogparser.cpp \
    src/registry.cpp \
    src/registryclient.cpp \
    src/verifier.cpp \
    src/installed.cpp \
    src/installer.cpp \
    src/theme.cpp

HEADERS += \
    src/http.h \
    src/catalogmodel.h \
    src/catalogentry.h \
    src/catalogparser.h \
    src/registry.h \
    src/registryclient.h \
    src/verifier.h \
    src/installed.h \
    src/installer.h \
    src/theme.h

RESOURCES += qml.qrc

macx {
    INCLUDEPATH += /opt/homebrew/include
    LIBS += -L/opt/homebrew/lib -lsodium
}
unix:!macx {
    LIBS += -lsodium
}
