TEMPLATE = app
CONFIG += console
TARGET = textviewer_test

QT = core core5compat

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
	../../../../thin_io/src

LIBS += -L$${DESTDIR} -ltext_encoding_detector -lqtutils -lcpputils -lthin_io
include(../../../../cpp-template-utils/3rdparty/catch2/catch2.pri)

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libtext_encoding_detector.a $${DESTDIR}/libqtutils.a $${DESTDIR}/libcpputils.a $${DESTDIR}/libthin_io.a
}

SOURCES += \
	main.cpp \
	cfilebytesource_test.cpp \
	codecblockdecoder_test.cpp \
	sampledencodingdetection_test.cpp \
	../src/cfilebytesource.cpp \
	../src/codecblockdecoder.cpp \
	../src/sampledencodingdetection.cpp

HEADERS += \
	../src/cfilebytesource.h \
	../src/codecblockdecoder.h \
	../src/sampledencodingdetection.h
