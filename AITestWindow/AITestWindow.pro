QT       += core gui

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++11

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    streammarkdownview.cpp

HEADERS += \
    mainwindow.h \
    streammarkdownview.h

FORMS += \
    mainwindow.ui

INCLUDEPATH += $$PWD/include/md4c

# md4c Markdown parser (platform-specific bundled libraries).
# Directory layout: lib/md4c/<platform>/; override from command line with:
#   qmake MD4C_PLATFORM=aarch64  (or mingw32)
# Default detection: MinGW32 -> mingw32, aarch64 cross compiler -> aarch64.
isEmpty(MD4C_PLATFORM) {
    win32-g++ {
        MD4C_PLATFORM = mingw32
    } else {
        contains(QMAKE_CXX, .*aarch64.*) {
            MD4C_PLATFORM = aarch64
        }
    }
}

!isEmpty(MD4C_PLATFORM) {
    MD4C_DIR = $$PWD/lib/md4c/$$MD4C_PLATFORM
    LIBS += -L$$MD4C_DIR -lmd4c-html -lmd4c
}

unix:!isEmpty(MD4C_PLATFORM) {
    QMAKE_LFLAGS += -Wl,--disable-new-dtags,-rpath,\'\$$ORIGIN\'
    QMAKE_POST_LINK += cp -f $$MD4C_DIR/libmd4c.so.0.5.3 $$OUT_PWD/libmd4c.so.0 && cp -f $$MD4C_DIR/libmd4c-html.so.0.5.3 $$OUT_PWD/libmd4c-html.so.0
}

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
