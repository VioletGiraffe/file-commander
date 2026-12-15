TEMPLATE = lib
TARGET   = plugin_systempreview

QT = core gui widgets

include(../../../global.pri)

Release:OUTPUT_DIR=release
Debug:OUTPUT_DIR=debug

DESTDIR = ../../../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../../../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../../../build/$${OUTPUT_DIR}/$${TARGET}
UI_DIR      = ../../../build/$${OUTPUT_DIR}/$${TARGET}
RCC_DIR     = ../../../build/$${OUTPUT_DIR}/$${TARGET}

INCLUDEPATH += \
	../../../qtutils \
	../../../cpputils \
	../../../cpp-template-utils \
	../../../image-processing \
	$$PWD/src/ \
	$$PWD/..

DEFINES += PLUGIN_MODULE

LIBS += -L$${DESTDIR} -limage-processing -lqtutils -lcpputils
win*: LIBS += -lole32 -lshlwapi -luser32
include(../../../cpputils/dependencies.pri)
include(../../../file-commander-core/pluginapi.pri)

HEADERS += \
	../viewerimagescaler.h \
	src/csystempreviewer.h \
	src/csystempreviewplugin.h \
	src/csystempreviewviewer.h

SOURCES += \
	src/csystempreviewplugin.cpp \
	src/csystempreviewviewer.cpp

# CSystemPreviewer, one implementation per platform
win*: SOURCES += src/csystempreviewer_win.cpp

mac*{
	LIBS += -framework AppKit -framework Quartz -framework UniformTypeIdentifiers # Quartz: Quick Look's preview view
	OBJECTIVE_SOURCES += src/csystempreviewer_mac.mm
}

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libimage-processing.a $${DESTDIR}/libcpputils.a $${DESTDIR}/libqtutils.a
}
