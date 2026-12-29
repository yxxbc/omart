TEMPLATE = app
TARGET = omart
QT += quick quickcontrols2 network concurrent
CONFIG += c++17
CONFIG -= app_bundle

SOURCES += \
    src/main.cpp \
    src/http.cpp \
    src/catalogmodel.cpp \
    src/cataloghelper.cpp \
    src/registry.cpp \
    src/registryclient.cpp \
    src/verifier.cpp \
    src/installed.cpp \
    src/installer.cpp \
    src/settings.cpp \
    src/theme.cpp \
    src/updateservice.cpp

HEADERS += \
    src/http.h \
    src/catalogmodel.h \
    src/catalogentry.h \
    src/cataloghelper.h \
    src/registry.h \
    src/registryclient.h \
    src/verifier.h \
    src/installed.h \
    src/installer.h \
    src/settings.h \
    src/theme.h \
    src/updateservice.h

RESOURCES += qml.qrc

# 目录索引助手：omart-catalog.fj（Fujine）生成的 C 源码 tools/omart-catalog.c 随仓库提供，
# 这里用系统 cc 编成和应用同目录的 omart-catalog（sqlite3 运行时 dlopen，不用 -lsqlite3）。
# 用系统 cc：macOS 上直接调 qmake 的 clang 绝对路径会找不到 SDK，/usr/bin/cc 包装器没这个问题。
CATALOG_HELPER_SRC = $$PWD/tools/omart-catalog.c
catalog_helper.target = $$OUT_PWD/omart-catalog
catalog_helper.depends = $$CATALOG_HELPER_SRC
catalog_helper.commands = cc -O2 -std=c99 -D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L $$shell_quote($$CATALOG_HELPER_SRC) -o $$shell_quote($$OUT_PWD/omart-catalog) $$QMAKE_LIBS_DYNLOAD
QMAKE_EXTRA_TARGETS += catalog_helper
PRE_TARGETDEPS += $$OUT_PWD/omart-catalog

target.path = /usr/bin
# 安装规则：omart-catalog 和应用一起装到 /usr/bin（应用从 applicationDirPath() 找它）
cataloghelper.path = /usr/bin
cataloghelper.files = $$OUT_PWD/omart-catalog
INSTALLS += target cataloghelper

macx {
    INCLUDEPATH += /opt/homebrew/include
    LIBS += -L/opt/homebrew/lib -lsodium
}
unix:!macx {
    LIBS += -lsodium
}
