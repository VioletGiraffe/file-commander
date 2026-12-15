// Submodule includes
#include "3rdparty/catch2/catch_runner.h"
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QApplication>
RESTORE_COMPILER_WARNINGS

int main(int argc, char* argv[])
{
#ifdef _WIN32
	// The HTML to Markdown conversion needs the system's font matching (see clipboardMarkdown), which offscreen lacks on Windows.
	// No test here opens a window.
	qputenv("QT_QPA_PLATFORM", "windows");
#endif

	// A headless caller selects the offscreen platform through QT_QPA_PLATFORM (the CI Linux run line does).
	QApplication app{ argc, argv };
	return runCatchSession(argc, argv);
}
