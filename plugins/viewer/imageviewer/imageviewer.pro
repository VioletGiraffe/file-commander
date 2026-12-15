TEMPLATE = lib
TARGET   = plugin_imageviewer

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
	../../../image-metadata/src \
	$$PWD/src/ \
	$$PWD/..

DEFINES += PLUGIN_MODULE

LIBS += -L$${DESTDIR} -limage-processing -limage-metadata -lqtutils -lcpputils
include(../../../file-commander-core/pluginapi.pri)

HEADERS += \
	../viewerimagescaler.h \
	src/cimageinfodialog.h \
	src/cimageviewerplugin.h \
	src/cimageviewer.h

SOURCES += \
	src/cimageviewerplugin.cpp \
	src/cimageviewer.cpp

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libimage-processing.a $${DESTDIR}/libimage-metadata.a $${DESTDIR}/libcpputils.a $${DESTDIR}/libqtutils.a
}
