TEMPLATE = app
TARGET   = FileCommander

# Single-source version: extracted from the VERSION_STRING define in src/version.h.
# Note: editing version.h does not re-run qmake; a local build regenerates version metadata only after the next qmake run (CI always runs it fresh).
VERSION_H_LINES  = $$cat($$PWD/src/version.h, lines)
VERSION_DEF_LINE = $$find(VERSION_H_LINES, VERSION_STRING)
VERSION = $$replace(VERSION_DEF_LINE, [^0-9.], )
isEmpty(VERSION): error("Failed to parse VERSION_STRING out of src/version.h")

# svg: the stylesheet's glyphs are SVG files, read by the qsvg image plugin
# core-private: theme/cthemeiconhandler.h (qtutils) includes a private header
QT = core gui widgets network svg core-private

include(../global.pri)

Release:OUTPUT_DIR=release
Debug:OUTPUT_DIR=debug

DESTDIR = ../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../build/$${OUTPUT_DIR}/$${TARGET}
UI_DIR      = ../build/$${OUTPUT_DIR}/$${TARGET}
RCC_DIR     = ../build/$${OUTPUT_DIR}/$${TARGET}

QMAKE_RESOURCE_FLAGS += -threshold 10 -compress-algo best -compress 19

INCLUDEPATH += \
	$$PWD/src/ \
	../qtutils \
	../cpputils \
	../cpp-template-utils \
	../code-editor/src \
	../github-releases-autoupdater/src

SOURCES += \
	src/main.cpp \
	src/cmainwindow.cpp \
	src/iconprovider/ciconprovider.cpp \
	src/iconprovider/ciconproviderimpl.cpp \
	src/commandoutput/ccommandoutputarea.cpp \
	src/commandoutput/ccommandoutputpane.cpp \
	src/functionkeybar/cfunctionkeybutton.cpp \
	src/panel/cbreadcrumbbar.cpp \
	src/panel/cdrivebar.cpp \
	src/panel/cpanelwidget.cpp \
	src/panel/cvolumeusagebar.cpp \
	src/panel/fileclipboard.cpp \
	src/panel/filecontextmenu.cpp \
	src/panel/tabviewstates.cpp \
	src/panel/filelistwidget/model/cfilelistmodel.cpp \
	src/panel/filelistwidget/cfilelistinteraction.cpp \
	src/panel/filelistwidget/cfiledetailsview.cpp \
	src/panel/filelistwidget/cfilelistviewbase.cpp \
	src/panel/filelistwidget/cfileflowview.cpp \
	src/panel/filelistwidget/filelistlook.cpp \
	src/settings/csettingspageinterface.cpp \
	src/settings/csettingspageedit.cpp \
	src/settings/csettingspageother.cpp \
	src/panel/filelistwidget/delegate/cfilelistdelegatebase.cpp \
	src/panel/filelistwidget/delegate/cfilebriefdelegate.cpp \
	src/panel/filelistwidget/delegate/cfiledetailsdelegate.cpp \
	src/panel/filelistwidget/delegate/cfilethumbnaildelegate.cpp \
	src/progressdialogs/cfileoperationconfirmationprompt.cpp \
	src/progressdialogs/waitwithprogressdialog.cpp \
	src/settings/csettingspageoperations.cpp \
	src/favoritelocationseditor/cfavoritelocationseditor.cpp \
	src/favoritelocationseditor/cfavoritelocationspopup.cpp \
	src/programseditor/cuserprogramsdialog.cpp \
	src/programseditor/userprogramsui.cpp \
	src/panel/filelistwidget/cfilelistfilterdialog.cpp \
	src/filessearchdialog/cfilessearchwindow.cpp \
	src/aboutdialog/aboutdialog.cpp \
	src/panel/cpaneldisplaycontroller.cpp \
	src/viewerwindow/cviewerpage.cpp \
	src/viewerwindow/cviewerwindow.cpp \
	src/tools/cbatchrenamedialog.cpp \
	src/tools/cduplicatefileswindow.cpp \
	src/tools/cduplicatesetsmodel.cpp \
	src/tools/cfilestatswindow.cpp \
	src/tools/cfoldercomparisonwindow.cpp \
	src/themes/stylesheet.cpp \
	src/themes/theme.cpp

HEADERS += \
	src/cmainwindow.h \
	src/iconprovider/ciconprovider.h \
	src/iconprovider/ciconproviderimpl.h \
	src/iconprovider/fileglyph.h \
	src/iconprovider/iconsize.h \
	src/commandoutput/ccommandoutputarea.h \
	src/commandoutput/ccommandoutputpane.h \
	src/functionkeybar/cfunctionkeybutton.h \
	src/functionkeybar/functionkeyform.h \
	src/panel/cbreadcrumbbar.h \
	src/panel/cdrivebar.h \
	src/panel/cpanelwidget.h \
	src/panel/cvolumeusagebar.h \
	src/panel/fileclipboard.h \
	src/panel/filecontextmenu.h \
	src/panel/tabviewstates.h \
	src/panel/filelistwidget/model/cfilelistmodel.h \
	src/panel/columns.h \
	src/panel/filelistwidget/cfilelistinteraction.h \
	src/panel/filelistwidget/cfiledetailsview.h \
	src/panel/filelistwidget/cfilelistviewbase.h \
	src/panel/filelistwidget/cfileflowview.h \
	src/panel/filelistwidget/ifilelistview.h \
	src/panel/filelistwidget/filelistlook.h \
	src/settings/csettingspageinterface.h \
	src/settings/csettingspageedit.h \
	src/settings/csettingspageother.h \
	src/panel/filelistwidget/delegate/cfilelistdelegatebase.h \
	src/panel/filelistwidget/delegate/cfilebriefdelegate.h \
	src/panel/filelistwidget/delegate/cfiledetailsdelegate.h \
	src/panel/filelistwidget/delegate/cfilethumbnaildelegate.h \
	src/progressdialogs/cfileoperationconfirmationprompt.h \
	src/progressdialogs/waitwithprogressdialog.h \
	src/settings/csettingspageoperations.h \
	src/favoritelocationseditor/cfavoritelocationseditor.h \
	src/favoritelocationseditor/cfavoritelocationspopup.h \
	src/programseditor/cuserprogramsdialog.h \
	src/programseditor/userprogramsui.h \
	src/panel/filelistwidget/cfilelistfilterdialog.h \
	src/filessearchdialog/cfilessearchwindow.h \
	src/tools/cbatchrenamedialog.h \
	src/tools/cduplicatefileswindow.h \
	src/tools/cduplicatesetsmodel.h \
	src/tools/cfilestatswindow.h \
	src/tools/cfoldercomparisonwindow.h \
	src/tools/csortbydatatreeitem.h \
	src/version.h \
	src/aboutdialog/aboutdialog.h \
	src/panel/cpaneldisplaycontroller.h \
	src/viewerwindow/cviewerpage.h \
	src/viewerwindow/cviewerwindow.h \
	src/themes/stylesheet.h \
	src/themes/theme.h

FORMS += \
	src/cmainwindow.ui \
	src/panel/cpanelwidget.ui \
	src/settings/csettingspageinterface.ui \
	src/settings/csettingspageedit.ui \
	src/settings/csettingspageother.ui \
	src/progressdialogs/cfileoperationconfirmationprompt.ui \
	src/settings/csettingspageoperations.ui \
	src/favoritelocationseditor/cfavoritelocationseditor.ui \
	src/filessearchdialog/cfilessearchwindow.ui \
	src/tools/cduplicatefileswindow.ui

LIBS += -L$${DESTDIR} -lautoupdater -lcode_editor -lksyntaxhighlighting -lqtutils -lcpputils
include(../cpputils/dependencies.pri)
include(../file-operations/libraries/fileoperationsui.pri)
include(../file-commander-core/pluginapi.pri)

win*{
	# C4702 in Qt's qnumeric.h comes from link-time code generation, which the warning pragmas around Qt includes don't cover
	QMAKE_CXXFLAGS += /wd4702

	# Read by .github/check_avx_functions.ps1, which checks that the exe does not need a CPU with AVX
	Release:QMAKE_LFLAGS += /MAP:$${DESTDIR}/$${TARGET}.map

	LIBS += -lole32 -lShell32 -lUser32 -lMpr

	RC_ICONS = resources/icon.ico
	QMAKE_TARGET_COMPANY = VioletGiraffe
	QMAKE_TARGET_PRODUCT = File Commander
	QMAKE_TARGET_DESCRIPTION = Dual-panel file manager
	QMAKE_TARGET_COPYRIGHT = Copyright (c) 2013 VioletGiraffe
}

mac*{
	ICON = resources/file_commander.icns
	# qmake's own template for an app, plus NSAppleEventsUsageDescription: the reason macOS shows when Get Info first sends Apple events to Finder
	QMAKE_INFO_PLIST = resources/Info.plist

	LIBS += -framework AppKit -framework Quartz # Quartz: Quick Look's panel

	HEADERS += src/panel/macshell.h
	OBJECTIVE_SOURCES += src/panel/macshell.mm

	# One real file per plugin, named like its install name: under any other name, macdeployqt looks for the plugin in /usr/lib.
	# Copied on every build, after the app: a rebuilt plugin does not relink the app.
	plugins_to_bundle.commands = cp -f -p $$OUT_PWD/$$DESTDIR/libplugin_*.1.dylib $$OUT_PWD/$$DESTDIR/$${TARGET}.app/Contents/MacOS/
	plugins_to_bundle.depends = all
	plugins_to_bundle.CONFIG = phony
	first.depends = plugins_to_bundle
	QMAKE_EXTRA_TARGETS += first plugins_to_bundle
}

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $${DESTDIR}/libautoupdater.a $${DESTDIR}/libcode_editor.a $${DESTDIR}/libksyntaxhighlighting.a $${DESTDIR}/libcpputils.a $${DESTDIR}/libqtutils.a
}

linux*|freebsd{
	# The file manager and UDisks2 services, for the file context menu
	QT += dbus

	HEADERS += src/panel/freedesktopshell.h
	SOURCES += src/panel/freedesktopshell.cpp
}

RESOURCES += \
	resources/app-resources.qrc

linux*|freebsd{
	#Installation

	isEmpty(PREFIX) {
		PREFIX = $${DESTDIR}/installation
	}
	target.path = $${PREFIX}/bin

	desktop.path = $${PREFIX}/share/applications/
	desktop.files += ../installer/linux/file_commander.desktop
	icon256.path = $${PREFIX}/share/icons/hicolor/256x256/apps
	icon256.files += resources/file_commander.png

	INSTALLS += icon256
	INSTALLS += desktop
	INSTALLS += target
}
