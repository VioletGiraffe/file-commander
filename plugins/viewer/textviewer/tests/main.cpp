// Submodule includes
#include "3rdparty/catch2/catch_runner.h"
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#ifdef _WIN32
#include <QFontDatabase>
#include <QStandardPaths>
#include <QString>
#endif
RESTORE_COMPILER_WARNINGS

int main(int argc, char* argv[])
{
	// A headless caller selects the offscreen platform through QT_QPA_PLATFORM
	QApplication app{ argc, argv };
#ifdef _WIN32
	// The offscreen platform has no fonts on Windows
	QFontDatabase::addApplicationFont(QStandardPaths::locate(QStandardPaths::FontsLocation, QStringLiteral("consola.ttf")));
#endif

	return runCatchSession(argc, argv);
}
