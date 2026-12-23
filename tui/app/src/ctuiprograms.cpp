#include "ctuiprograms.h"
#include "ctuiviewer.h"

#include "shell/cshell.h"


// Submodule includes
#include "ctuidialogs.h"
#include "ctuiterminal.h"


DISABLE_COMPILER_WARNINGS
#include <QProcess>
RESTORE_COMPILER_WARNINGS

void editFile(const QString& filePath)
{
	if (auto edited = editFileInTerminal(filePath); !edited)
		showMessage(QStringLiteral("Failed to edit the file"), edited.error());
}

void runShell(const QString& folder)
{
#ifdef _WIN32
	const char* const variable = "COMSPEC";
	const QString fallback = QStringLiteral("cmd.exe");
#else
	const char* const variable = "SHELL";
	const QString fallback = QStringLiteral("/bin/sh");
#endif
	const QString shell = qEnvironmentVariableIsEmpty(variable) ? fallback : qEnvironmentVariable(variable);
	if (auto ran = runInTerminal(shell, {}, folder, WaitForEnter::No); !ran)
		showMessage(QStringLiteral("Failed to start %1").arg(shell), ran.error());
}

void openDocument(const QString& filePath)
{
#ifdef _WIN32
	if (auto opened = OsShell::openWithDefaultApplication(filePath, nullptr); !opened)
		showMessage(QStringLiteral("Failed to open the file"), opened.error());
#else
#ifdef __APPLE__
	const bool desktopShown = qEnvironmentVariableIsEmpty("SSH_CONNECTION"); // Over SSH the desktop is the Mac's, not the user's
	const QString opener = QStringLiteral("open");
#else
	const bool desktopShown = !qEnvironmentVariableIsEmpty("DISPLAY") || !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
	const QString opener = QStringLiteral("xdg-open");
#endif
	if (!desktopShown)
	{
		viewFile(filePath);
		return;
	}

	QProcess process;
	process.setProgram(opener);
	process.setArguments({ filePath });
	// The opener and the application it starts would write over the panels
	process.setStandardInputFile(QProcess::nullDevice());
	process.setStandardOutputFile(QProcess::nullDevice());
	process.setStandardErrorFile(QProcess::nullDevice());
	if (!process.startDetached())
		showMessage(QStringLiteral("Failed to start %1").arg(opener), process.errorString());
#endif
}
