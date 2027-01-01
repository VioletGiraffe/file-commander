TEMPLATE = app
CONFIG += console
TARGET = textviewer_test

QT = core gui widgets core5compat

include(../../../../global.pri)

# global.pri's LTO removed: only tests with benchmarks use LTO
# MSVC keeps /GL and /LTCG: linking the /GL-built libraries forces LTCG
QMAKE_CFLAGS   -= -flto=auto -ffat-lto-objects -flto=thin
QMAKE_CXXFLAGS -= -flto=auto -ffat-lto-objects -flto=thin
QMAKE_LFLAGS   -= -flto=auto -flto=thin

Release:OUTPUT_DIR=release
Debug:OUTPUT_DIR=debug

DESTDIR  = ../../../../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../../../../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../../../../build/$${OUTPUT_DIR}/$${TARGET}
UI_DIR      = ../../../../build/$${OUTPUT_DIR}/$${TARGET}
RCC_DIR     = ../../../../build/$${OUTPUT_DIR}/$${TARGET}

INCLUDEPATH += \
	../src \
	../../../../qtutils \
	../../../../cpputils \
	../../../../cpp-template-utils \
	../../../../cpp-template-utils/3rdparty \
	../../../../text-encoding-detector/text-encoding-detector/src \
	../../../../code-editor/src \
	../../../../file-commander-core/include \
	../../../../file-commander-core/src \
	../../../../thin_io/src

LIBS += -L$${DESTDIR} -lcode_editor -lksyntaxhighlighting -ltext_encoding_detector -lqtutils -lcpputils -lthin_io
include(../../../../cpputils/dependencies.pri)
include(../../../../cpp-template-utils/3rdparty/catch2/catch2.pri)

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libcode_editor.a $${DESTDIR}/libksyntaxhighlighting.a $${DESTDIR}/libtext_encoding_detector.a $${DESTDIR}/libqtutils.a $${DESTDIR}/libcpputils.a $${DESTDIR}/libthin_io.a
}

SOURCES += \
	main.cpp \
	cfilebytesource_test.cpp \
	codecblockdecoder_test.cpp \
	ctextviewer_test.cpp \
	sampledencodingdetection_test.cpp \
	../src/cfilebytesource.cpp \
	../src/codecblockdecoder.cpp \
	../src/ctextviewer.cpp \
	../src/sampledencodingdetection.cpp \
	../../../../file-commander-core/src/plugininterface/cfileviewer.cpp

HEADERS += \
	../src/cfilebytesource.h \
	../src/codecblockdecoder.h \
	../src/ctextviewer.h \
	../src/sampledencodingdetection.h \
	../../../../file-commander-core/src/plugininterface/cfileviewer.h
