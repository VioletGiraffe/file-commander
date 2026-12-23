#include "shell/terminalcommand.h"

#include "filesystemhelperfunctions.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "system/appimage.hpp"
#include "system/commandlink.hpp"


DISABLE_COMPILER_WARNINGS
#include <QCoreApplication>
#include <QFile>
#include <QStringBuilder>
RESTORE_COMPILER_WARNINGS

#include <expected>
#include <filesystem>
#include <system_error>

// The file that starts the terminal UI when run as fcterm. Empty when there is none.
[[nodiscard]] static std::filesystem::path terminalUiPath()
{
	// The fcterm inside an AppImage is mounted only while the app runs. installer/linux/AppRun starts it for the link's name.
	if (std::filesystem::path appImage = runningAppImagePath(); !appImage.empty())
		return appImage;

	std::error_code ignored;
	return std::filesystem::canonical(QFile::encodeName(QCoreApplication::applicationDirPath() % QStringLiteral("/fcterm")).toStdString(), ignored);
}

UserMessage installTerminalCommand()
{
	const QString title = QObject::tr("Install 'fcterm' command");

	const std::filesystem::path target = terminalUiPath();
	if (target.empty())
		return { MessageSeverity::Error, title, QObject::tr("The terminal UI, fcterm, is missing from %1").arg(QCoreApplication::applicationDirPath()) };

	const std::filesystem::path linkPath = commandLinkPath("fcterm");
	const QString link = QFile::decodeName(linkPath.c_str());

	const std::expected<CommandLinkOutcome, CommandLinkError> result = installCommandLink(linkPath, target);
	if (!result)
	{
		const QString details = QFile::decodeName(result.error().details.c_str());
		const QString removeFirst = QStringLiteral("\n\n") % QObject::tr("Remove it first if you want it to start this copy of File Commander.");
		switch (result.error().reason)
		{
		case CommandLinkError::Reason::NotALink:
			return { MessageSeverity::Warning, title, QObject::tr("%1 already exists and is not a link.").arg(link) % removeFirst };
		case CommandLinkError::Reason::LinksElsewhere:
			return { MessageSeverity::Warning, title, QObject::tr("%1 already points to %2").arg(link, details) % removeFirst };
		case CommandLinkError::Reason::SystemError:
			break;
		}

		QString text = QObject::tr("Could not create %1: %2").arg(link, details);
#ifdef __APPLE__
		// Over SSH the credentials dialog cannot be answered
		text += QStringLiteral("\n\n") % QObject::tr("To create it yourself, run in a terminal:") % QStringLiteral("\nsudo mkdir -p ")
			% shellQuotedPath(QFile::decodeName(linkPath.parent_path().c_str())) % QStringLiteral("\nsudo ln -sfn ")
			% shellQuotedPath(QFile::decodeName(target.c_str())) % u' ' % shellQuotedPath(link);
#endif
		return { MessageSeverity::Error, title, text };
	}

	if (*result == CommandLinkOutcome::Cancelled)
		return { MessageSeverity::Information, title, QObject::tr("Cancelled: %1 was not created.").arg(link) };

	QString text = *result == CommandLinkOutcome::Created
		? QObject::tr("Type fcterm in a terminal to start the terminal UI.\n\nLink created: %1").arg(link)
		: QObject::tr("The command is already installed: %1").arg(link);
#ifndef __APPLE__ // There /usr/local/bin is on the default PATH, and an app started from Finder does not have the terminal's
	if (const std::filesystem::path folder = linkPath.parent_path(); !isFolderOnPath(folder))
	{
		text += QStringLiteral("\n\n") % QObject::tr("%1 is not on PATH. Logging in again may add it; if not, add it in your shell's startup file.")
			.arg(QFile::decodeName(folder.c_str()));
	}
#endif
	return { MessageSeverity::Information, title, text };
}
