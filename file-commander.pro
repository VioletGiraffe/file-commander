TEMPLATE = subdirs

SUBDIRS = textviewerplugin ksyntaxhighlighting code_editor imageviewerplugin csvviewerplugin folderviewerplugin qt_app qtutils text_encoding_detector file_commander_core pluginapi fileoperations fileoperationsui autoupdater cpputils image-processing image-metadata cpp-template-utils thin_io tvision terminal_ui_support fcterm

autoupdater.subdir = github-releases-autoupdater

text_encoding_detector.subdir = text-encoding-detector/text-encoding-detector

fileoperations.subdir = file-operations/libraries/fileoperations
fileoperationsui.subdir = file-operations/libraries/fileoperationsui

# Everything linking core also links fileoperations and thin_io: core calls into both.
imageviewerplugin.subdir = plugins/viewer/imageviewer
imageviewerplugin.depends = pluginapi file_commander_core fileoperations image-processing image-metadata qtutils thin_io cpputils

ksyntaxhighlighting.subdir = code-editor/ksyntaxhighlighting
code_editor.subdir = code-editor

textviewerplugin.subdir = plugins/viewer/textviewer
textviewerplugin.depends = code_editor ksyntaxhighlighting pluginapi file_commander_core fileoperations text_encoding_detector qtutils thin_io cpputils

csvviewerplugin.subdir = plugins/viewer/csvviewer
csvviewerplugin.depends = pluginapi file_commander_core fileoperations text_encoding_detector qtutils thin_io cpputils

folderviewerplugin.subdir = plugins/viewer/folderviewer
folderviewerplugin.depends = pluginapi file_commander_core fileoperations qtutils thin_io cpputils

file_commander_core.subdir = file-commander-core

pluginapi.subdir = file-commander-core/pluginapi

tvision.subdir = terminal-ui-support/tvision-lib
terminal_ui_support.subdir = terminal-ui-support

# The terminal UI
fcterm.subdir = tui/app
fcterm.depends = terminal_ui_support tvision file_commander_core fileoperations thin_io cpputils

qt_app.subdir  = qt-app
qt_app.depends = pluginapi file_commander_core fileoperations fileoperationsui qtutils code_editor ksyntaxhighlighting imageviewerplugin textviewerplugin csvviewerplugin folderviewerplugin autoupdater image-processing thin_io cpputils

# The operating system's previewers: implemented on Windows and macOS
win*|mac*{
	SUBDIRS += systempreviewplugin
	systempreviewplugin.subdir = plugins/viewer/systempreview
	systempreviewplugin.depends = pluginapi file_commander_core fileoperations image-processing qtutils thin_io cpputils
	qt_app.depends += systempreviewplugin
}
