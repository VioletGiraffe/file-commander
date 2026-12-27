#include "cmainwindow.h"
#include "iconprovider/ciconprovider.h"
#include "themes/theme.h"

#include "ccontroller.h"
#include "pluginengine/cpluginengine.h"
#include "pluginengine/cthumbnailprovider.h"
#include "pluginengine/imageresizing.h"
#include "settings.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "logger/cloggerinmemory.h"
#include "shelloperations/cshelloperationrunner.h"
#include "system/processfilepath.hpp"
#include "system/win_utils.hpp"
#include "theme/cthemecontroller.h"
#include "ui/widget-gallery/cwidgetgallery.h"
#include "utils/imagescaling.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QDebug>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QRect>
#include <QSettings>
#include <QStringList>
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#ifdef _WIN32
#include <Windows.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string_view>
#include <vector>

namespace {
QtMessageHandler g_previousMessageHandler = nullptr;

// Global sink for every Qt message (qDebug/qInfo/qWarning/qCritical, plus our asserts, which route through qInfo).
// Captures into the in-memory log so "Report a Bug" can display it, then reproduces the output the default handler
// would have written, so console/debugger visibility isn't lost. Fires on any thread; CLoggerInMemory is thread-safe.
void appMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
	const QString formatted = qFormatLogMessage(type, context, message);
	loggerInstance<CLoggerInMemory>().log(formatted);

	if (g_previousMessageHandler)
		g_previousMessageHandler(type, context, message);
	else
	{
		fprintf(stderr, "%s\n", qUtf8Printable(formatted));
		fflush(stderr);
#ifdef _WIN32
		const QString line = formatted + QLatin1Char('\n');
		OutputDebugStringW(reinterpret_cast<const wchar_t*>(line.utf16()));
#endif
	}

	if (type == QtFatalMsg)
		abort(); // Installing a handler suppresses Qt's own abort-on-fatal; keep the process terminating as before.
}

// Exit code of a --test-launch[=N] run, empty if not one: N is the plugin count the build produced.
std::optional<int> testLaunchExitCode(const QStringList& arguments, size_t loadedPluginCount)
{
	const QString countPrefix = "--test-launch=";
	for (const QString& argument : arguments)
	{
		if (argument == "--test-launch")
			return 0;
		if (!argument.startsWith(countPrefix))
			continue;

		bool countValid = false;
		const uint expectedPluginCount = argument.sliced(countPrefix.size()).toUInt(&countValid);
		if (!countValid)
		{
			qCritical().noquote() << "Invalid argument" << argument;
			return 1;
		}
		if (expectedPluginCount != loadedPluginCount)
		{
			qCritical().nospace() << "Test launch: " << loadedPluginCount << " plugins loaded, expected " << expectedPluginCount;
			return 1;
		}
		return 0;
	}

	return std::nullopt;
}

// Unix only: a Windows GUI program cannot run in the console it was started from
#ifndef _WIN32
constexpr std::string_view terminalUiArgument = "--tui";

// True for --tui, and where the GUI would not show on the user's screen. An explicit QT_QPA_PLATFORM needs no display.
// The Linux AppImage's AppRun makes the same choice first: this executable needs the system's X11 and GL libraries just to start.
[[nodiscard]] bool terminalUiRequested(int argc, char* argv[])
{
	if (std::any_of(argv + 1, argv + argc, [](const char* argument) { return argument == terminalUiArgument; }))
		return true;
	if (!qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
		return false;

#if defined __APPLE__
	return !qEnvironmentVariableIsEmpty("SSH_CONNECTION"); // Over SSH the GUI would open on the Mac's own screen
#else
	return qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
#endif
}

// Replaces this process with fcterm, beside this executable, keeping its terminal and the arguments other than --tui.
// Returns only on failure, with this program's exit code.
[[nodiscard]] int runTerminalUi(int argc, char* argv[])
{
	const std::filesystem::path terminalUiPath = processFilePath().parent_path() / "fcterm";
	std::vector<char*> arguments{ const_cast<char*>(terminalUiPath.c_str()) };
	std::copy_if(argv + 1, argv + argc, std::back_inserter(arguments), [](const char* argument) { return argument != terminalUiArgument; });
	arguments.push_back(nullptr);
	execv(terminalUiPath.c_str(), arguments.data());
	std::fprintf(stderr, "Failed to start %s: %s\n", terminalUiPath.c_str(), std::strerror(errno));
	return 1;
}
#endif

// Removes the settings of the style, colour scheme and stylesheet options that the themes replaced.
// A pinned light or dark scheme carries over to CThemeController.
void migrateLegacyAppearanceSettings()
{
	const QString colorSchemeKey = QStringLiteral("Interface/ColorScheme");
	const QString styleGroup = QStringLiteral("Interface/Style"); // the style name, and the stylesheet text beneath it

	QSettings settings;
	const int colorScheme = settings.value(colorSchemeKey).toInt();
	if (colorScheme == static_cast<int>(Qt::ColorScheme::Light) || colorScheme == static_cast<int>(Qt::ColorScheme::Dark))
		CThemeController::instance().setSchemePreference(static_cast<Qt::ColorScheme>(colorScheme));

	settings.remove(colorSchemeKey);
	settings.remove(styleGroup);
}

// Settings from before the built-in editor: an editor program other than Notepad stays F4's editor
void migrateExternalEditorSetting()
{
	QSettings settings;
	if (settings.contains(KEY_EDITOR_USE_EXTERNAL))
		return;

	const QString editorPath = settings.value(KEY_EDITOR_PATH).toString();
	const bool isNotepad = QFileInfo{ editorPath }.completeBaseName().compare(QStringLiteral("notepad"), Qt::CaseInsensitive) == 0; // "notepad" alone runs it too
	settings.setValue(KEY_EDITOR_USE_EXTERNAL, !editorPath.isEmpty() && !isNotepad);
}
}

int main(int argc, char *argv[])
{
#ifndef _WIN32
	if (terminalUiRequested(argc, argv))
		return runTerminalUi(argc, argv);
#endif

	g_previousMessageHandler = qInstallMessageHandler(appMessageHandler);

	AdvancedAssert::setLoggingFunc([](const char* message){
		qInfo() << message;
	});

	QImageReader::setAllocationLimit(2048); // raise Qt's 256 MB decode cap; 67 MP at 3x8 bits already exceeds it

	CO_INIT_HELPER(COINIT_APARTMENTTHREADED);

	qInfo().nospace() << "Built with Qt " << QT_VERSION_STR << ", running with Qt " << qVersion();
	assert_r(std::string_view{QT_VERSION_STR} == qVersion());

	QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

	QApplication app(argc, argv);

	// fcterm sets the same names: the two front ends share their settings
	QApplication::setApplicationName("File Commander");
	QApplication::setOrganizationName("GitHubSoft");
	// The window's app ID on Wayland and its application ID on X11: desktops match windows to desktop entries by it.
	// installer/linux/file_commander.desktop must be named after it: the AppImage's desktop entry is that file.
	QApplication::setDesktopFileName(QStringLiteral("file_commander"));

	migrateLegacyAppearanceSettings();
	migrateExternalEditorSetting();
	installTheme(app);

	CShellOperationRunner shellOperations;
	// Null until the window exists: the first listing can finish before that.
	// controller.shutdown() ends every listing before the window is destroyed.
	std::atomic<CMainWindow*> windowToWake{ nullptr };
	CController controller{ [&windowToWake] {
		if (CMainWindow* window = windowToWake.load())
			window->drainUiQueuesSoon();
	} };
	// Resizes on the calling thread, without the thread pool: icons and thumbnails are small, and thumbnails are made on several threads already
	setApplicationImageScaler([](QImage& dest, const QImage& source, const QRect& srcRect, const ScaleFilter filter) {
		resizeImage(dest, source, srcRect, filter);
	});
	// The app's only one. Must outlive the plugin engine, whose proxies refer to it.
	CThumbnailProvider thumbnailProvider;
	CPluginEngine pluginEngine{controller, thumbnailProvider};
	// The window's panel widgets unsubscribe from this and from thumbnailProvider when destroyed: both must outlive the window
	CIconProvider iconProvider;

	CMainWindow w{controller, pluginEngine, shellOperations, iconProvider, thumbnailProvider};
	windowToWake = &w;
	w.updateInterface();

	// For checking the themes against every stock control
	if (app.arguments().contains(QStringLiteral("--widget-gallery")))
		CWidgetGalleryWindow::showNew();

	// quit(), not exit(): quit() closes the windows before the event loop ends.
	// ~CMainWindow must not run on an active window: the deactivation in ~QWidget sends a focus-out to CMainWindow's slots after its members are gone.
	const auto testLaunchResult = testLaunchExitCode(app.arguments(), pluginEngine.activePluginInfo().size());
	if (testLaunchResult)
		QTimer::singleShot(5000, qApp, &QCoreApplication::quit);

	const int exitCode = app.exec();
	// Must precede ~CMainWindow: the shell dialogs these operations put up are owned by its native window.
	shellOperations.waitForPendingOperations();
	controller.shutdown();
	return testLaunchResult.value_or(exitCode);
}
