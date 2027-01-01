TEMPLATE = subdirs

SUBDIRS = fileoperations fileoperationsui foldercomparison filesystemobject filesystemobject-high-level panel controller filesearchengine batchrename filecomparator userprograms filesystemhelpers shell fileoperationlaunch xdgapplications
SUBDIRS += qtutils cpputils cpp-template-utils catch2-runner test-utils thin_io

# The file-operation suites live with their module.
fileoperations.subdir = ../../file-operations/tests/fileoperations
fileoperationsui.subdir = ../../file-operations/tests/fileoperationsui
foldercomparison.subdir = ../../file-operations/tests/foldercomparison
test-utils.subdir = ../../file-operations/test-utils

SUBDIRS += fileoperations-lib fileoperations-testhooks-lib fileoperationsui-lib
fileoperations-lib.subdir = ../../file-operations/libraries/fileoperations
fileoperations-testhooks-lib.subdir = ../../file-operations/libraries/fileoperations-testhooks
fileoperationsui-lib.subdir = ../../file-operations/libraries/fileoperationsui

SUBDIRS += core
core.file = ../file-commander-core.pro

# The automated GUI-component tests live with the UI sources but build and run with the test suite.
SUBDIRS += gui-fileoperations
gui-fileoperations.subdir = ../../qt-app/gui-tests/fileoperations
gui-fileoperations.depends = core fileoperations-testhooks-lib fileoperationsui-lib qtutils cpputils thin_io catch2-runner

SUBDIRS += gui-filelist
gui-filelist.subdir = ../../qt-app/gui-tests/filelist
gui-filelist.depends = core fileoperations-lib qtutils cpputils thin_io catch2-runner

SUBDIRS += gui-clipboard
gui-clipboard.subdir = ../../qt-app/gui-tests/clipboard
gui-clipboard.depends = core fileoperations-lib qtutils cpputils thin_io catch2-runner

SUBDIRS += csvviewer
csvviewer.subdir = ../../plugins/viewer/csvviewer/tests
csvviewer.depends = cpputils catch2-runner

SUBDIRS += folderviewer
folderviewer.subdir = ../../plugins/viewer/folderviewer/tests
folderviewer.depends = core fileoperations-lib qtutils cpputils thin_io catch2-runner

SUBDIRS += textviewer text-encoding-detector
textviewer.subdir = ../../plugins/viewer/textviewer/tests
textviewer.depends = code-editor ksyntaxhighlighting text-encoding-detector qtutils cpputils thin_io catch2-runner
text-encoding-detector.subdir = ../../text-encoding-detector/text-encoding-detector

SUBDIRS += qtutils-tests
qtutils-tests.subdir = ../../qtutils/tests/qtutils_test
qtutils-tests.depends = qtutils cpputils catch2-runner

SUBDIRS += code-editor ksyntaxhighlighting code-editor-tests
code-editor.subdir = ../../code-editor
ksyntaxhighlighting.subdir = ../../code-editor/ksyntaxhighlighting
code-editor-tests.subdir = ../../code-editor/tests/code_editor_test
code-editor-tests.depends = code-editor ksyntaxhighlighting qtutils cpputils catch2-runner

# The terminal UI suite drives fcterm in a pseudo-terminal, so fcterm builds with the suites
SUBDIRS += tvision terminal_ui_support fcterm tui
tvision.subdir = ../../terminal-ui-support/tvision-lib
terminal_ui_support.subdir = ../../terminal-ui-support
fcterm.subdir = ../../tui/app
fcterm.depends = terminal_ui_support tvision core fileoperations-lib thin_io cpputils
tui.subdir = ../../tui/tests
tui.depends = fcterm catch2-runner

# Built with the suites so they cannot rot, but never run by the test scripts: see doc/testing.md, "Listing benchmark" and "File list map benchmark".
SUBDIRS += listing-benchmark filelist-hashmap-benchmark filestatistics-benchmark
# The same for file-operations/doc/testing.md, "Transfer benchmark"
SUBDIRS += transfer-benchmark
transfer-benchmark.subdir = ../../file-operations/tests/transfer-benchmark

cpp-template-utils.subdir = ../../cpp-template-utils
catch2-runner.subdir = ../../cpp-template-utils/3rdparty/catch2
cpputils.subdir = ../../cpputils
thin_io.subdir = ../../thin_io

qtutils.subdir = ../../qtutils
qtutils.depends = cpputils

test-utils.depends = qtutils

# Every one of these links a file-operation library, and thin_io with it.
fileoperations.depends = fileoperations-testhooks-lib test-utils thin_io catch2-runner
filesystemobject.depends = core fileoperations-lib qtutils thin_io catch2-runner
filesystemobject-high-level.depends = core fileoperations-lib qtutils thin_io catch2-runner
fileoperationsui.depends = fileoperations-testhooks-lib fileoperationsui-lib qtutils cpputils thin_io catch2-runner
foldercomparison.depends = fileoperations-lib cpputils test-utils thin_io catch2-runner
panel.depends = core fileoperations-lib qtutils cpputils test-utils thin_io catch2-runner
controller.depends = core fileoperations-lib qtutils cpputils thin_io catch2-runner
filesearchengine.depends = core fileoperations-lib qtutils cpputils test-utils thin_io catch2-runner
batchrename.depends = core fileoperations-lib qtutils cpputils thin_io catch2-runner
filecomparator.depends = core fileoperations-lib qtutils cpputils thin_io catch2-runner
userprograms.depends = core fileoperations-lib qtutils thin_io catch2-runner
filesystemhelpers.depends = core fileoperations-lib qtutils thin_io catch2-runner
fileoperationlaunch.depends = core fileoperations-lib qtutils thin_io catch2-runner
shell.depends = core fileoperations-lib qtutils thin_io catch2-runner
xdgapplications.depends = core fileoperations-lib qtutils thin_io catch2-runner
listing-benchmark.depends = core fileoperations-lib qtutils thin_io
filelist-hashmap-benchmark.depends = core fileoperations-lib qtutils thin_io
filestatistics-benchmark.depends = core fileoperations-lib qtutils thin_io
transfer-benchmark.depends = fileoperations-lib cpputils thin_io
