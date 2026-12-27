TEMPLATE = lib
TARGET   = plugin_folderviewer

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
	$$PWD/src/

DEFINES += PLUGIN_MODULE

LIBS += -L$${DESTDIR} -lqtutils -lcpputils
include(../../../cpputils/dependencies.pri)
include(../../../file-commander-core/pluginapi.pri)

HEADERS += \
	src/cfiletypebreakdown.h \
	src/cfoldersizes.h \
	src/cfolderviewer.h \
	src/cfolderviewerplugin.h \
	src/creadmeview.h \
	src/cthumbnailgrid.h \
	src/foldersizes.h \
	src/foldersummary.h \
	src/readmetext.h

SOURCES += \
	src/cfiletypebreakdown.cpp \
	src/cfoldersizes.cpp \
	src/cfolderviewer.cpp \
	src/cfolderviewerplugin.cpp \
	src/creadmeview.cpp \
	src/cthumbnailgrid.cpp \
	src/foldersizes.cpp \
	src/foldersummary.cpp \
	src/readmetext.cpp

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libcpputils.a $${DESTDIR}/libqtutils.a
}
