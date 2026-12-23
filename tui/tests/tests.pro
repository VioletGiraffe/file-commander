TEMPLATE = app
TARGET   = tui_test
CONFIG += console
CONFIG -= app_bundle

include(../../file-commander-core/config.pri)
QT += gui # QImage

# global.pri's LTO removed: only tests with benchmarks use LTO
QMAKE_CFLAGS   -= -flto=auto -ffat-lto-objects -flto=thin
QMAKE_CXXFLAGS -= -flto=auto -ffat-lto-objects -flto=thin
QMAKE_LFLAGS   -= -flto=auto -flto=thin

# The suite drives the fcterm built beside it
DESTDIR  = ../../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../../build/$${OUTPUT_DIR}/$${TARGET}

include(../../cpp-template-utils/3rdparty/catch2/catch2.pri)
include(../../terminal-ui-support/test-harness/test-harness.pri)

INCLUDEPATH += ../../file-operations/test-utils/src/ # link_helpers.hpp is header-only, so no test_utils link dependency

# The code tested directly rather than through fcterm
INCLUDEPATH += ../app/src
HEADERS += \
	../app/src/imagecells.h \
	../app/src/imageloader.h \
	../app/src/rasterimage.h \
	../app/src/sixelimage.h \
	../app/src/terminalgraphics.h
SOURCES += \
	../app/src/imagecells.cpp \
	../app/src/imageloader.cpp \
	../app/src/rasterimage.cpp \
	../app/src/sixelimage.cpp \
	../app/src/terminalgraphics.cpp
LIBS += -L$${DESTDIR} -lcpputils
win*: LIBS += -lUser32
mac*|linux*|freebsd: PRE_TARGETDEPS += $${DESTDIR}/libcpputils.a

SOURCES += \
	imagecellstests.cpp \
	imageloadertests.cpp \
	main.cpp \
	terminalgraphicstests.cpp \
	tuitests.cpp
