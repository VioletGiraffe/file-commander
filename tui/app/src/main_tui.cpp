#include "ctuiapplication.h"
#include "ctuifields.h"
#include "rasterimage.h"

#include "ccontroller.h"

#include "assert/advanced_assert.h"
#include "compiler/compiler_warnings_control.h"

#define Uses_TEventQueue
DISABLE_COMPILER_WARNINGS
#include <tvision/tv.h>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSettings>
#include <QStringBuilder>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace {
std::mutex g_logMutex;
QFile* g_logFile = nullptr; // Guarded by g_logMutex

// Fires on any thread. stderr would draw over the terminal UI, so messages go to a file.
void logToFile(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
	const QByteArray line = qFormatLogMessage(type, context, message).toUtf8() + '\n';
	{
		std::lock_guard lock{ g_logMutex };
		if (g_logFile)
		{
			g_logFile->write(line);
			g_logFile->flush();
		}
	}

	if (type == QtFatalMsg)
		abort(); // Installing a handler suppresses Qt's own abort on a fatal message
}
}

int main(int argc, char* argv[])
{
	QCoreApplication app{ argc, argv };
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
		QString errorText;
		const QImage image = readRasterImage(parser.value(testLoadImageOption), errorText);
		if (image.isNull())
		{
			std::fprintf(stderr, "%s\n", qUtf8Printable(errorText));
			return 1;
		}
		std::printf("%dx%d\n", image.width(), image.height());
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

	QFile logFile{ QDir::tempPath() % QStringLiteral("/file-commander-tui.log") };
	if (logFile.open(QFile::WriteOnly | QFile::Truncate))
		g_logFile = &logFile;
	qInstallMessageHandler(logToFile);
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
		CTuiApplication tui{ controller };
		eventQueueReady = true;
		tui.run();

		controller.shutdown();
		tui.shutDown();
	}

	qInstallMessageHandler(nullptr);
	{
		std::lock_guard lock{ g_logMutex };
		g_logFile = nullptr;
	}

	return 0;
}
