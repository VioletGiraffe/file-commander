TEMPLATE = app
CONFIG += console
TARGET = folderviewer_test

QT = core

include(../../../../global.pri)

# global.pri's LTO removed: only tests with benchmarks use LTO
# MSVC keeps /GL and /LTCG: linking the /GL-built qtutils, cpputils and thin_io forces LTCG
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
	../../../../cpp-template-utils

LIBS += -L$${DESTDIR} -lqtutils -lcpputils
include(../../../../cpp-template-utils/3rdparty/catch2/catch2.pri)
include(../../../../file-commander-core/core.pri)

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libqtutils.a $${DESTDIR}/libcpputils.a
}

SOURCES += \
	main.cpp \
	foldersizes_test.cpp \
	foldersummary_test.cpp \
	readmetext_test.cpp \
	../src/foldersizes.cpp \
	../src/foldersummary.cpp \
	../src/readmetext.cpp

HEADERS += \
	../src/foldersizes.h \
	../src/foldersummary.h \
	../src/readmetext.h
