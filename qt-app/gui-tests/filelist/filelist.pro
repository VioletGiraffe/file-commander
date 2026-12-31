TEMPLATE = app
TARGET   = filelist_test
CONFIG += console

include(../../../file-commander-core/config.pri)

# testlib: QAbstractItemModelTester
# svg: the file glyphs go through qtutils' CTintedSvgIconEngine
QT += widgets testlib svg

# global.pri's LTO removed: only tests with benchmarks use LTO
# MSVC keeps /GL and /LTCG: linking the /GL-built qtutils, cpputils and thin_io forces LTCG
QMAKE_CFLAGS   -= -flto=auto -ffat-lto-objects -flto=thin
QMAKE_CXXFLAGS -= -flto=auto -ffat-lto-objects -flto=thin
QMAKE_LFLAGS   -= -flto=auto -flto=thin

# C4702 in Qt's qnumeric.h comes from link-time code generation, which the warning pragmas around Qt includes don't cover
win*:QMAKE_CXXFLAGS += /wd4702

DESTDIR  = ../../../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../../../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../../../build/$${OUTPUT_DIR}/$${TARGET}
UI_DIR      = ../../../build/$${OUTPUT_DIR}/$${TARGET}
RCC_DIR     = ../../../build/$${OUTPUT_DIR}/$${TARGET}

LIBS += -L$${DESTDIR} -lqtutils -lcpputils
include(../../../cpputils/dependencies.pri)
include(../../../cpp-template-utils/3rdparty/catch2/catch2.pri)

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libqtutils.a $${DESTDIR}/libcpputils.a
}

INCLUDEPATH += \
	../../src/ \
	../../../file-commander-core/src/

INCLUDEPATH += ../../../file-operations/test-utils/src/ \
	../../../file-commander-core/core-tests/common/

include(../../../file-commander-core/core.pri)

SOURCES += \
	main.cpp \
	filelistmodeltests.cpp \
	filelistupdatetests.cpp \
	duplicatesetsmodeltests.cpp \
	thumbnailcachetests.cpp \
	thumbnailprovidertests.cpp \
	flowviewtests.cpp \
	../../src/iconprovider/ciconprovider.cpp \
	../../src/iconprovider/ciconproviderimpl.cpp \
	../../../file-commander-core/src/pluginengine/cthumbnailprovider.cpp \
	../../src/panel/filelistwidget/cfilelistinteraction.cpp \
	../../src/panel/filelistwidget/cfiledetailsview.cpp \
	../../src/panel/filelistwidget/cfilelistviewbase.cpp \
	../../src/panel/filelistwidget/cfileflowview.cpp \
	../../src/panel/filelistwidget/filelistlook.cpp \
	../../src/panel/filelistwidget/delegate/cfilelistdelegatebase.cpp \
	../../src/panel/filelistwidget/delegate/cfilebriefdelegate.cpp \
	../../src/panel/filelistwidget/delegate/cfiledetailsdelegate.cpp \
	../../src/panel/filelistwidget/delegate/cfilethumbnaildelegate.cpp \
	../../src/panel/filelistwidget/model/cfilelistmodel.cpp \
	../../src/tools/cduplicatesetsmodel.cpp \
	../../../file-operations/test-utils/src/crandomdatagenerator.cpp

HEADERS += \
	filelisttesthelpers.h \
	../../../file-commander-core/core-tests/common/filelisttestitems.h \
	../../src/iconprovider/ciconprovider.h \
	../../src/iconprovider/ciconproviderimpl.h \
	../../../file-commander-core/src/pluginengine/cthumbnailprovider.h \
	../../src/iconprovider/fileglyph.h \
	../../src/iconprovider/iconsize.h \
	../../src/panel/filelistwidget/cfilelistinteraction.h \
	../../src/panel/filelistwidget/cfiledetailsview.h \
	../../src/panel/filelistwidget/cfilelistviewbase.h \
	../../src/panel/filelistwidget/cfileflowview.h \
	../../src/panel/filelistwidget/ifilelistview.h \
	../../src/panel/filelistwidget/filelistlook.h \
	../../src/panel/filelistwidget/delegate/cfilelistdelegatebase.h \
	../../src/panel/filelistwidget/delegate/cfilebriefdelegate.h \
	../../src/panel/filelistwidget/delegate/cfiledetailsdelegate.h \
	../../src/panel/filelistwidget/delegate/cfilethumbnaildelegate.h \
	../../src/panel/filelistwidget/model/cfilelistmodel.h \
	../../src/tools/cduplicatesetsmodel.h
