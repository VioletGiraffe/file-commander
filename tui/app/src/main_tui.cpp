#include "ctuiapplication.h"
#include "rasterimage.h"
#include "terminalgraphics.h"

#include "ccontroller.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "compiler/compiler_warnings_control.h"
#include "ctuifields.h"
#include "ctuilogfile.h"


#define Uses_TEventQueue
DISABLE_COMPILER_WARNINGS
#include <tvision/tv.h>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QSettings>
#include <QStringBuilder>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <cstdio>

int main(int argc, char* argv[])
{
	qunsetenv("ARGV0"); // Set by the AppImage runtime. A zsh opened from here would run every command under this name.
	QCoreApplication app{ argc, argv };
#ifdef __APPLE__
	// A process started through a link outside the app bundle has no main bundle: Qt then misses the bundle's qt.conf, which locates the plugins
	QCoreApplication::addLibraryPath(QCoreApplication::applicationDirPath() % QStringLiteral("/../PlugIns"));
#endif
	// The GUI's names: the two front ends share their settings, tabs included
	QCoreApplication::setOrganizationName(QStringLiteral("GitHubSoft"));
	QCoreApplication::setApplicationName(QStringLiteral("File Commander"));

	QCommandLineParser parser;
	parser.addHelpOption();
	const QCommandLineOption settingsDirOption{ QStringLiteral("settings-dir"), QStringLiteral("Keeps the settings in an INI file under <folder>."), QStringLiteral("folder") };
	parser.addOption(settingsDirOption);
	// For CI: shows that the image libraries and plugins load where the package runs
	QCommandLineOption testLoadImageOption{ QStringLiteral("test-load-image"), QStringLiteral("Loads <file>, prints its size and exits: 0 on success, 1 on failure."), QStringLiteral("file") };
	testLoadImageOption.setFlags(QCommandLineOption::HiddenFromHelp);
	parser.addOption(testLoadImageOption);
	parser.addPositionalArgument(QStringLiteral("folder"), QStringLiteral("The folder to open on the left side; the working folder by default."), QStringLiteral("[folder]"));
	parser.process(app);
	if (parser.isSet(testLoadImageOption))
	{
		const RasterImage read = readRasterImage(parser.value(testLoadImageOption));
		if (read.image.isNull())
		{
			std::fprintf(stderr, "%s\n", qUtf8Printable(read.errorText));
			return 1;
		}
		std::printf("%dx%d\n", read.image.width(), read.image.height());
		return 0;
	}

	if (parser.isSet(settingsDirOption))
	{
		QSettings::setDefaultFormat(QSettings::IniFormat);
		QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, parser.value(settingsDirOption));
	}

	const QStringList folderArguments = parser.positionalArguments();
	if (folderArguments.size() > 1)
		parser.showHelp(1);
	const QString startFolder = folderArguments.isEmpty() ? QDir::currentPath() : QDir::cleanPath(QFileInfo{ folderArguments.front() }.absoluteFilePath());
	if (!QFileInfo{ startFolder }.isDir())
	{
		std::fprintf(stderr, "Not a folder: %s\n", qUtf8Printable(QDir::toNativeSeparators(startFolder)));
		return 1;
	}

	const CTuiLogFile logFile{ QDir::tempPath() % QStringLiteral("/file-commander-tui.log") };
	AdvancedAssert::setLoggingFunc([](const char* message) { qInfo() << message; });

	{
		// TEventQueue::wakeUp requires a constructed TApplication: the first listing can finish before that
		std::atomic<bool> eventQueueReady{ false };
		CController controller{ [&eventQueueReady] {
			if (eventQueueReady)
				TEventQueue::wakeUp();
		} };
		controller.showFolderInItsTabOrActiveTab(Panel::LeftPanel, startFolder); // The terminal UI starts on the left side
		// Before the application allocates the block: the default 1 KiB holds few entries for all the dialogs' fields
		historySize = 8 * 1024;
		detectTerminalGraphics();
		CTuiApplication tui{ controller };
		eventQueueReady = true;
		tui.run();

		controller.shutdown();
		tui.shutDown();
	}

	return 0;
}
