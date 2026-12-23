TEMPLATE = app
TARGET   = fcterm

QT = core gui # gui: QImage only, never a QGuiApplication

CONFIG += console
CONFIG -= app_bundle

include(../../global.pri)

Release:OUTPUT_DIR=release
Debug:OUTPUT_DIR=debug

DESTDIR     = ../../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../../build/$${OUTPUT_DIR}/$${TARGET}

INCLUDEPATH += $$PWD/src

SOURCES += \
	src/main_tui.cpp \
	src/ctuiapplication.cpp \
	src/ctuibatchrenamedialog.cpp \
	src/ctuicolourtheme.cpp \
	src/ctuifavoritesdialog.cpp \
	src/ctuifilelist.cpp \
	src/ctuifileoperations.cpp \
	src/ctuifinddialog.cpp \
	src/ctuifoldercomparison.cpp \
	src/ctuipalette.cpp \
	src/ctuipanel.cpp \
	src/ctuiprograms.cpp \
	src/ctuisettingsdialog.cpp \
	src/ctuiviewer.cpp \
	src/imagecells.cpp \
	src/imageloader.cpp \
	src/rasterimage.cpp \
	src/sixelimage.cpp \
	src/terminalgraphics.cpp

HEADERS += \
	src/ctuiapplication.h \
	src/ctuibatchrenamedialog.h \
	src/ctuicolourtheme.h \
	src/ctuifavoritesdialog.h \
	src/ctuifieldhistories.h \
	src/ctuifilelist.h \
	src/ctuifileoperations.h \
	src/ctuifinddialog.h \
	src/ctuifoldercomparison.h \
	src/ctuipalette.h \
	src/ctuipanel.h \
	src/ctuiprograms.h \
	src/ctuisettingsdialog.h \
	src/ctuiusermessage.h \
	src/ctuiviewer.h \
	src/imagecells.h \
	src/imageloader.h \
	src/rasterimage.h \
	src/sixelimage.h \
	src/terminalgraphics.h

include(../../terminal-ui-support/terminal-ui-support.pri)
include(../../file-commander-core/core.pri)
