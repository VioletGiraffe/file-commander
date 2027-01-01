TEMPLATE = lib
TARGET   = plugin_textviewer

QT = core gui widgets core5compat

CONFIG -= flat

include(../../../global.pri)

Release:OUTPUT_DIR=release
Debug:OUTPUT_DIR=debug

DESTDIR = ../../../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../../../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../../../build/$${OUTPUT_DIR}/$${TARGET}
UI_DIR      = ../../../build/$${OUTPUT_DIR}/$${TARGET}
RCC_DIR     = ../../../build/$${OUTPUT_DIR}/$${TARGET}

DEFINES += PLUGIN_MODULE

LIBS += -L$${DESTDIR} -lcode_editor -lksyntaxhighlighting -lqtutils -ltext_encoding_detector -lcpputils
include(../../../file-commander-core/pluginapi.pri)

QMAKE_RESOURCE_FLAGS += -threshold 10 -compress-algo best -compress 19

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libcode_editor.a $${DESTDIR}/libksyntaxhighlighting.a $${DESTDIR}/libtext_encoding_detector.a $${DESTDIR}/libcpputils.a $${DESTDIR}/libqtutils.a
}

INCLUDEPATH += \
	../../../qtutils \
	../../../cpputils \
	../../../cpp-template-utils \
	../../../cpp-template-utils/3rdparty \ #stupid boost
	../../../text-encoding-detector/text-encoding-detector/src \
	../../../code-editor/src \
	$$PWD/src/

HEADERS += \
	src/cfilebytesource.h \
	src/codecblockdecoder.h \
	src/sampledencodingdetection.h \
	src/ctextviewerplugin.h \
	src/ctextviewer.h

SOURCES += \
	src/cfilebytesource.cpp \
	src/codecblockdecoder.cpp \
	src/sampledencodingdetection.cpp \
	src/ctextviewerplugin.cpp \
	src/ctextviewer.cpp

RESOURCES += \
	src/icons.qrc
