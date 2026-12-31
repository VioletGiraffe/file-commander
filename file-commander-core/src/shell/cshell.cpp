#include "cshell.h"

#include "filesystemhelperfunctions.h"
#include "settings.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "compiler/compiler_warnings_control.h"
#include "paths/pathsyntax.h"
#include "system/win_utils.hpp"
#include "utility/on_scope_exit.hpp"


DISABLE_COMPILER_WARNINGS
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QStringBuilder>
#include <QTemporaryFile>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <string.h> // memset
#include <string_view>
#include <vector>

#if defined __linux__ || defined __FreeBSD__
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#include "system/shellcontextmenu.hpp" // cpputils
#include "system/shellidlist.hpp" // cpputils
#include "windows_path_win.hpp" // thin_io

#include <Windows.h>
#include <ShObjIdl.h>
#include <ShlObj.h>
#include <windowsx.h>
#include <shellapi.h>
#include <winnetwk.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#endif

QString OsShell::defaultTerminalCommand()
{
#ifdef __APPLE__
	return QStringLiteral("Terminal");
#else
#ifdef _WIN32
	static constexpr const char* knownTerminals[][2]{
		{ "wt.exe", "-d {dir}" }, // Windows Terminal
		{ "pwsh.exe", nullptr }, // New powershell?
		{ "powershell.exe", nullptr }, // Classic powershell
		{ "cmd.exe", nullptr }
	};
#elif defined __linux__ || defined __FreeBSD__
	// The user's choice, by convention
	if (const QString terminal = qEnvironmentVariable("TERMINAL"); !terminal.isEmpty())
		return terminal;

	static constexpr const char* knownTerminals[][2]{
		{ "x-terminal-emulator", nullptr }, // The system's choice on Debian and its derivatives
		{ "konsole", nullptr }, // KDE
		{ "gnome-terminal", nullptr }, // Gnome
		// Without --new-window, ptyxis only raises its existing window
		{ "ptyxis", "--new-window --working-directory={dir}" }, // Gnome
		{ "kgx", "--working-directory={dir}" }, // Gnome Console
		{ "io.elementary.terminal", nullptr }, // Pantheon (Elementary OS)
		{ "pantheon-terminal", nullptr }, // io.elementary.terminal's former name
		{ "xfce4-terminal", nullptr }, // Xfce
		{ "qterminal", nullptr },
		{ "lxterminal", "--working-directory={dir}" },
		{ "kitty", nullptr },
		{ "alacritty", nullptr },
		{ "xterm", nullptr }
	};
#else
#pragma message("unknown platform")
	static constexpr const char* knownTerminals[][2]{
		{ "", nullptr }
	};
#endif

	for (const auto& candidate : knownTerminals)
	{
		const QString qstring = candidate[0];
		if (OsShell::isInPath(qstring))
			return candidate[1] ? (qstring + ' ' + candidate[1]) : qstring;
	}

	return {};
#endif
}

QString OsShell::terminalCommand()
{
	const QString configuredCommand = QSettings{}.value(KEY_OTHER_TERMINAL_COMMAND).toString();
	return !configuredCommand.isEmpty() ? configuredCommand : defaultTerminalCommand();
}

#ifdef _WIN32
// Resolves `program` in cmd's search order: the working dir unless NoDefaultCurrentDirectoryInExePath excludes it, then PATH,
// each directory trying the PATHEXT extensions when the name has none. Empty when nothing matches.
static QString resolvedProgramPath(const QString& program, const QString& workingDir)
{
	QStringList directories;
	if (::NeedCurrentDirectoryForExePathW(reinterpret_cast<const wchar_t*>(program.utf16())))
		directories += workingDir;
	if (!program.contains('\\') && !program.contains('/'))
		directories += qEnvironmentVariable("PATH").split(';', Qt::SkipEmptyParts);

	const QStringList extensions = QFileInfo{ program }.suffix().isEmpty()
		? qEnvironmentVariable("PATHEXT", QStringLiteral(".COM;.EXE;.BAT;.CMD")).split(';', Qt::SkipEmptyParts)
		: QStringList{ QString{} };

	for (const QString& directory : directories)
	{
		for (const QString& extension : extensions)
		{
			if (const QFileInfo candidate{ QDir{ directory }.absoluteFilePath(program + extension) }; candidate.isFile())
				return candidate.absoluteFilePath();
		}
	}

	return {};
}

namespace {

struct LeadingProgram
{
	QString program;
	qsizetype end; // The closing quote or the space after the program; -1 when the program ends the line
};

}

// The program ends at its closing quote, or at the first space when unquoted. Requires a trimmed `line`.
static std::optional<LeadingProgram> leadingProgram(const QString& line)
{
	const bool quoted = line.startsWith('"');
	const qsizetype programEnd = quoted ? line.indexOf('"', 1) : line.indexOf(' ');
	if (quoted && programEnd < 0)
		return std::nullopt;

	QString program = quoted ? line.mid(1, programEnd - 1) : line.left(programEnd);
	if (program.isEmpty())
		return std::nullopt;

	return LeadingProgram{ .program = std::move(program), .end = programEnd };
}

QString OsShell::commandLineProgramPath(const QString& commandLine, const QString& workingDir)
{
	const auto leading = leadingProgram(commandLine.trimmed());
	return leading ? resolvedProgramPath(leading->program, workingDir) : QString{};
}

// The invocation of a line that launches without cmd: no shell syntax, and a program found in cmd's search order
static std::optional<OsShell::ProgramInvocation> invocationWithoutShell(const QString& commandLine, const QString& workingDir, const bool guiProgramsOnly)
{
	// Variable expansion, redirection, pipes, chaining and grouping all need cmd; % expands even inside quotes
	bool inQuotes = false;
	for (const QChar c : commandLine)
	{
		if (c == '"')
			inQuotes = !inQuotes;
		else if (c == '%' || (!inQuotes && QStringView{ u"&|<>^()" }.contains(c)))
			return std::nullopt;
	}

	const QString line = commandLine.trimmed();
	const auto leading = leadingProgram(line);
	if (!leading)
		return std::nullopt;

	// Not found also covers cmd built-ins
	QString programPath = resolvedProgramPath(leading->program, workingDir);
	if (programPath.isEmpty())
		return std::nullopt;

	QString arguments = leading->end < 0 ? QString{} : line.mid(leading->end + 1).trimmed();
	// A bare cmd is interactive: through the shell it reads the null stdin and exits at once
	if (arguments.isEmpty() && QFileInfo{ programPath }.fileName().compare(QStringLiteral("cmd.exe"), Qt::CaseInsensitive) == 0)
	{
		// cmd does not support a UNC current directory: pushd maps a temporary drive letter for it
		if (const QString nativeWorkingDir = toNativeSeparators(workingDir); nativeWorkingDir.startsWith(QStringLiteral("\\\\")))
			return OsShell::ProgramInvocation{ .programPath = std::move(programPath), .arguments = QStringLiteral("/k pushd \"") % nativeWorkingDir % '"', .workingDir = {} };

		return OsShell::ProgramInvocation{ .programPath = std::move(programPath), .arguments = {}, .workingDir = workingDir };
	}

	if (guiProgramsOnly)
	{
		// The high word is the Windows version a GUI program targets: 0 for a console program, a batch file, a non-executable file and a failed query
		const DWORD_PTR exeType = ::SHGetFileInfoW(reinterpret_cast<const wchar_t*>(toNativeSeparators(programPath).utf16()), 0, nullptr, 0, SHGFI_EXETYPE);
		if (HIWORD(exeType) == 0)
			return std::nullopt;
	}
	// A batch file goes through the shell: cmd runs it, and takes a UNC working dir only through pushd
	else if (const QString extension = QFileInfo{ programPath }.suffix().toLower(); extension == QStringLiteral("bat") || extension == QStringLiteral("cmd"))
		return std::nullopt;

	return OsShell::ProgramInvocation{ .programPath = std::move(programPath), .arguments = std::move(arguments), .workingDir = workingDir };
}

std::optional<OsShell::ProgramInvocation> OsShell::guiProgramInvocation(const QString& commandLine, const QString& workingDir)
{
	return invocationWithoutShell(commandLine, workingDir, true);
}

std::optional<OsShell::ProgramInvocation> OsShell::directInvocation(const QString& commandLine, const QString& workingDir)
{
	return invocationWithoutShell(commandLine, workingDir, false);
}
#else
QString OsShell::commandLineProgramPath(const QString& commandLine, const QString& workingDir)
{
	const QStringList words = QProcess::splitCommand(commandLine);
	if (words.empty())
		return {};

	const QString& program = words.front();
	if (!program.contains('/'))
		return QStandardPaths::findExecutable(program);

	const QFileInfo file{ QDir{ workingDir }.absoluteFilePath(program) };
	return file.isFile() && file.isExecutable() ? file.absoluteFilePath() : QString{};
}

// sh returns at once for a program started with & or through open.
std::optional<OsShell::ProgramInvocation> OsShell::guiProgramInvocation(const QString& /*commandLine*/, const QString& /*workingDir*/)
{
	return std::nullopt;
}
#endif

#ifdef _WIN32

static QString launchErrorText(const DWORD errorCode)
{
	const QString message = QString::fromStdString(ErrorStringFromErrorCode(errorCode));
	return !message.isEmpty() ? message : QStringLiteral("Error code %1").arg(errorCode);
}

// `path` with its mapped drive letter replaced by the network path behind it; unchanged when not on a mapped drive
static QString withMappedDriveAsNetworkPath(const QString& path)
{
	if (path.size() < 2 || path[1] != ':')
		return path;

	const std::wstring drive = path.left(2).toStdWString();
	std::vector<wchar_t> networkPath(MAX_PATH);
	auto length = static_cast<DWORD>(networkPath.size());
	DWORD result = ::WNetGetConnectionW(drive.c_str(), networkPath.data(), &length);
	if (result == ERROR_MORE_DATA)
	{
		networkPath.resize(length);
		result = ::WNetGetConnectionW(drive.c_str(), networkPath.data(), &length);
	}

	if (result != NO_ERROR)
		return path;

	return QString::fromWCharArray(networkPath.data()) + path.mid(2);
}

// A null verb is the file type's default verb.
// SEE_MASK_FLAG_NO_UI suppresses the shell's error message boxes, not its "Open with" prompt.
// The error is the reason for the failure, never empty; cancelling a prompt the shell shows is not a failure.
static std::expected<void, QString> shellExecute(const wchar_t* verb, const wchar_t* file, const QString& arguments, const QString& workingDir, HWND parentWindow)
{
	const QString workingDirNative = toNativeSeparators(workingDir);

	SHELLEXECUTEINFOW shExecInfo;
	::memset(&shExecInfo, 0, sizeof(shExecInfo));

	shExecInfo.cbSize = sizeof(SHELLEXECUTEINFOW);
	shExecInfo.fMask = SEE_MASK_FLAG_NO_UI;
	shExecInfo.hwnd = parentWindow;
	shExecInfo.lpVerb = verb;
	shExecInfo.lpFile = file;
	shExecInfo.lpParameters = arguments.isEmpty() ? nullptr : reinterpret_cast<const WCHAR*>(arguments.utf16());
	shExecInfo.lpDirectory = workingDirNative.isEmpty() ? nullptr : reinterpret_cast<const WCHAR*>(workingDirNative.utf16());
	shExecInfo.nShow = SW_SHOWNORMAL;
	shExecInfo.hInstApp = nullptr;

	if (ShellExecuteExW(&shExecInfo) == 0)
	{
		if (const DWORD error = ::GetLastError(); error != ERROR_CANCELLED) // Operation canceled by the user
		{
			QString errorText = launchErrorText(error);
			qInfo() << "ShellExecuteExW failed when trying to run" << QString::fromWCharArray(file) << "in" << workingDirNative;
			qInfo() << errorText;

			return std::unexpected{ std::move(errorText) };
		}
	}

	return {};
}

std::expected<void, QString> OsShell::runExecutable(const QString& command, const QString& arguments, const QString& workingDir)
{
	return runExe(command, arguments, workingDir, false);
}

std::expected<void, QString> OsShell::runExe(const QString& command, const QString& arguments, const QString& workingDir, bool asAdmin)
{
	// The extended-length form: ShellExecuteExW accepts it, and without it MAX_PATH caps what can be launched.
	// A bare program name is left alone, so resolution through PATH still works.
	const thin_io::windows_path_buffer commandNative{ reinterpret_cast<const wchar_t*>(command.utf16()) };
	if (!commandNative)
		return std::unexpected{ launchErrorText(commandNative.error_code()) };

	return shellExecute(asAdmin ? L"runas" : L"open", commandNative.c_str(), arguments, workingDir, nullptr);
}

std::expected<void, QString> OsShell::openWithDefaultApplication(const QString& path, void* parentWindow)
{
	const QString nativePath = toNativeSeparators(path);
	QString folder = QFileInfo{ path }.absolutePath();
	// A process's current folder cannot be longer: the program starts in the app's own folder instead
	if (folder.size() >= MAX_PATH - 1)
		folder.clear();

	const auto window = static_cast<HWND>(parentWindow);
	// The program that opens the file receives this path, and not every program accepts the extended-length form
	if (nativePath.size() < MAX_PATH)
		return shellExecute(nullptr, reinterpret_cast<const wchar_t*>(nativePath.utf16()), {}, folder, window);

	const thin_io::windows_path_buffer extendedPath{ reinterpret_cast<const wchar_t*>(nativePath.utf16()) };
	if (!extendedPath)
		return std::unexpected{ launchErrorText(extendedPath.error_code()) };

	return shellExecute(nullptr, extendedPath.c_str(), {}, folder, window);
}
#else
std::expected<void, QString> OsShell::startDetached(const QString& program, QStringList arguments, const QString& workingDir)
{
	QProcess process;
	process.setProgram(program);
	process.setArguments(std::move(arguments));
	process.setWorkingDirectory(workingDir);
	if (!process.startDetached())
		return std::unexpected{ process.errorString() };

	return {};
}

std::expected<void, QString> OsShell::runExecutable(const QString& command, const QString& arguments, const QString& workingDir)
{
	std::optional<QStringList> argumentList = splitShellWords(arguments);
	if (!argumentList)
		return std::unexpected{ QStringLiteral("Unfinished quote or escape in the arguments: %1").arg(arguments) };

	return startDetached(command, std::move(*argumentList), workingDir);
}

bool OsShell::isProgramFile(const QString& path)
{
	// Exec decides for anything this does not read.
	// Only a regular file is read: opening a FIFO blocks until it has a writer.
	if (!QFileInfo{ path }.isFile())
		return true;

	QFile file{ path };
	// A binary can be executable without being readable
	if (!file.open(QIODevice::ReadOnly))
		return true;

	char start[4]{};
	const qint64 bytesRead = file.read(start, sizeof(start));
	const std::string_view magic{ start, bytesRead > 0 ? static_cast<size_t>(bytesRead) : 0 };
	if (magic.starts_with("#!"))
		return true;

#ifdef __APPLE__
	// Mach-O 64- and 32-bit, then universal 32- and 64-bit
	static constexpr std::string_view machOMagics[]{ "\xCF\xFA\xED\xFE", "\xCE\xFA\xED\xFE", "\xCA\xFE\xBA\xBE", "\xCA\xFE\xBA\xBF" };
	return std::ranges::find(machOMagics, magic) != std::ranges::end(machOMagics);
#else
	return magic == "\x7F" "ELF";
#endif
}
#endif

// Opens terminalCommand in `folder`. A non-empty `script` is the program the terminal runs; never passed on Windows.
static std::expected<void, QString> startTerminal(QString folder, [[maybe_unused]] const bool admin, [[maybe_unused]] const QString& script)
{
#ifdef __APPLE__
	// open only hands the request to Launch Services: a longer wait means it hangs
	QProcess openProcess;
	openProcess.start(QStringLiteral("open"), { QStringLiteral("-a"), OsShell::terminalCommand(), script.isEmpty() ? folder : script });
	if (!openProcess.waitForFinished(5000))
		return std::unexpected{ openProcess.errorString() };

	if (openProcess.exitStatus() != QProcess::NormalExit || openProcess.exitCode() != 0)
	{
		const QString errorOutput = QString::fromLocal8Bit(openProcess.readAllStandardError()).trimmed();
		return std::unexpected{ !errorOutput.isEmpty() ? errorOutput : QStringLiteral("open failed with exit code %1").arg(openProcess.exitCode()) };
	}

	return {};
#else
	QString commandLine = OsShell::terminalCommand().trimmed();
	if (commandLine.isEmpty())
		return std::unexpected{ QStringLiteral("No terminal found: set one in Settings → Other") };

#ifdef _WIN32
	// An elevated process does not see the user's mapped drive letters
	if (admin)
		folder = withMappedDriveAsNetworkPath(folder);
#endif

	commandLine.replace(QStringLiteral("{dir}"), shellQuotedPath(folder));

#ifdef _WIN32
	const auto leading = leadingProgram(commandLine);
	if (!leading)
		return std::unexpected{ QStringLiteral("Unfinished quote in the terminal command: %1").arg(commandLine) };

	QString arguments = leading->end < 0 ? QString{} : commandLine.mid(leading->end + 1).trimmed();

	// Not every shell starts in its working folder, so the shell command changes it
	const QString nativeFolder = toNativeSeparators(folder);
	const QString programName = QFileInfo{ leading->program }.completeBaseName().toLower();
	QString changeFolderArguments;
	if (programName == QStringLiteral("pwsh") || programName == QStringLiteral("powershell"))
	{
		// PowerShell expands $ and ` inside double quotes; -Path treats [ ] as wildcards
		QString singleQuotedFolder = nativeFolder;
		singleQuotedFolder.replace('\'', QStringLiteral("''"));
		changeFolderArguments = QStringLiteral("-NoExit -Command \"Set-Location -LiteralPath '%1'\"").arg(singleQuotedFolder);
	}
	else if (programName == QStringLiteral("cmd"))
		changeFolderArguments = QStringLiteral("/k \"pushd %1\"").arg(shellQuotedPath(nativeFolder)); // cd refuses a UNC path

	if (!arguments.isEmpty() && !changeFolderArguments.isEmpty())
		arguments += ' ';
	arguments += changeFolderArguments;

	return OsShell::runExe(leading->program, arguments, folder, admin);
#else
	if (admin)
		return std::unexpected{ QStringLiteral("An administrator terminal is not supported on this platform") };

	std::optional<QStringList> words = splitShellWords(commandLine);
	if (!words)
		return std::unexpected{ QStringLiteral("Unfinished quote or escape in the terminal command: %1").arg(commandLine) };

	const QString program = words->takeFirst();
	if (!script.isEmpty())
	{
		// -e is the xterm convention, and what Debian requires of x-terminal-emulator
		// gnome-terminal deprecated -e in favor of --, and ptyxis has no -e
		// kitty takes the program right after its own options
		const QString terminal = QFileInfo{ program }.fileName();
		if (terminal == QStringLiteral("gnome-terminal") || terminal == QStringLiteral("ptyxis"))
			*words << QStringLiteral("--");
		else if (terminal != QStringLiteral("kitty"))
			*words << QStringLiteral("-e");

		*words << script;
	}

	return OsShell::startDetached(program, std::move(*words), folder);
#endif
#endif
}

std::expected<void, QString> OsShell::openTerminal(QString folder, const bool admin)
{
	return startTerminal(std::move(folder), admin, {});
}

#ifndef _WIN32
// A script in the temp folder that deletes itself, then runs `commandLine` in `workingDir`. Returns its path.
// `keepOpen`: the script ends in the user's shell.
static std::expected<QString, QString> createLauncherScript(const QString& commandLine, const QString& workingDir, const bool keepOpen)
{
	// .command: the extension macOS terminals run
	QTemporaryFile script{ QDir::tempPath() % QStringLiteral("/file-commander-XXXXXX.command") };
	QString text = QStringLiteral("#!/bin/sh\nrm -- \"$0\"\ncd -- ") % shellQuotedPath(workingDir) % QStringLiteral(" || exit\n") % commandLine % '\n';
	if (keepOpen)
		text += QStringLiteral("exec \"${SHELL:-/bin/sh}\"\n");

	if (!script.open() || script.write(text.toLocal8Bit()) < 0 || !script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
		return std::unexpected{ script.errorString() };

	script.setAutoRemove(false);
	return script.fileName();
}

std::expected<void, QString> OsShell::runCommandLineInTerminal(const QString& commandLine, const QString& workingDir, const bool keepOpen)
{
	const auto script = createLauncherScript(commandLine, workingDir, keepOpen);
	if (!script)
		return std::unexpected{ script.error() };

	auto started = startTerminal(workingDir, false, *script);
	// The script deletes itself only once the terminal runs it
	if (!started)
		QFile::remove(*script);

	return started;
}

// True when sh, run in `workingDir`, cannot find `command`. False when the lookup itself fails: the launch reports that.
static bool isUnknownToSh(const QString& command, const QString& workingDir)
{
	QProcess lookup;
	lookup.setWorkingDirectory(workingDir);
	lookup.start(QStringLiteral("/bin/sh"), { QStringLiteral("-c"), QStringLiteral("command -v -- \"$1\""), QStringLiteral("sh"), command });
	return lookup.waitForFinished(5000) && lookup.exitStatus() == QProcess::NormalExit && lookup.exitCode() != 0;
}

std::expected<void, QString> OsShell::runCommandLineDetached(const QString& commandLine, const QString& workingDir)
{
	// sh's own error message reaches nobody once detached, so the leading word is looked up first.
	// Only a word sh takes literally can be: shellQuotedPath leaves exactly those unchanged.
	const QString command = commandLine.simplified().section(' ', 0, 0);
	if (shellQuotedPath(command) == command && isUnknownToSh(command, workingDir))
		return std::unexpected{ QStringLiteral("Command not found or not executable: %1").arg(command) };

	return startDetached(QStringLiteral("/bin/sh"), { QStringLiteral("-c"), commandLine }, workingDir);
}
#endif

#ifdef _WIN32
using Microsoft::WRL::ComPtr;

namespace {

class CItemIdListReleaser {
public:
	explicit CItemIdListReleaser(PIDLIST_ABSOLUTE idList) : _idList(idList) {}
	~CItemIdListReleaser() { if (_idList) CoTaskMemFree(_idList); }
private:
	PIDLIST_ABSOLUTE _idList;
};

enum class UnresolvedPaths { Fail, Skip };

// `nativePaths` may be in different folders. Null on failure, and when no path resolves.
ComPtr<IShellItemArray> createShellItemArray(const std::vector<std::wstring>& nativePaths, const UnresolvedPaths unresolvedPaths)
{
	std::vector<PIDLIST_ABSOLUTE> idLists;
	EXEC_ON_SCOPE_EXIT([&idLists] {
		for (const PIDLIST_ABSOLUTE idList : idLists)
			ILFree(idList);
	});

	idLists.reserve(nativePaths.size());
	for (const std::wstring& path : nativePaths)
	{
		PIDLIST_ABSOLUTE idl = ILCreateFromPathW(path.c_str());
		if (!idl)
			idl = simpleParsedIdList(path.c_str());
		if (!idl)
		{
			qInfo() << "No shell ID list for path" << QString::fromStdWString(path);
			if (unresolvedPaths == UnresolvedPaths::Fail)
				return nullptr;
			continue;
		}
		idLists.push_back(idl);
	}

	if (idLists.empty())
		return nullptr;

	ComPtr<IShellItemArray> iArray;
	const HRESULT result = SHCreateShellItemArrayFromIDLists((UINT)idLists.size(), (PCIDLIST_ABSOLUTE_ARRAY)idLists.data(), iArray.GetAddressOf());
	if (!SUCCEEDED(result) || !iArray)
	{
		qInfo() << "SHCreateShellItemArrayFromIDLists failed";
		return nullptr;
	}

	return iArray;
}

[[nodiscard]] bool setPreferredDropEffect(IDataObject& data, const DWORD effect)
{
	const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(effect));
	if (!memory)
		return false;

	*static_cast<DWORD*>(GlobalLock(memory)) = effect;
	GlobalUnlock(memory);

	FORMATETC format{ static_cast<CLIPFORMAT>(RegisterClipboardFormat(CFSTR_PREFERREDDROPEFFECT)), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
	STGMEDIUM medium{};
	medium.tymed = TYMED_HGLOBAL;
	medium.hGlobal = memory;
	if (SUCCEEDED(data.SetData(&format, &medium, TRUE)))
		return true;

	GlobalFree(memory);
	return false;
}

// Another process can hold the clipboard open for a moment
HRESULT retryWhileClipboardBusy(const auto& clipboardCall)
{
	HRESULT result = clipboardCall();
	for (int retry = 0; result == CLIPBRD_E_CANT_OPEN && retry < 4; ++retry)
	{
		::Sleep(50);
		result = clipboardCall();
	}
	return result;
}

} // namespace

bool OsShell::openShellContextMenuForObjects(const std::vector<std::wstring>& objects, void * parentWindow)
{
	POINT cursor{};
	::GetCursorPos(&cursor);
	const RECT atCursor{ cursor.x, cursor.y, cursor.x, cursor.y };
	const std::vector<std::filesystem::path> paths(objects.cbegin(), objects.cend());
	const std::function<void()> runVerb = pickShellContextMenuVerb(paths, reinterpret_cast<HWND>(parentWindow), atCursor);
	if (!runVerb)
		return false;

	runVerb();
	return true;
}

bool OsShell::putObjectsOnClipboard(const std::vector<std::wstring>& objects, const bool cut)
{
	assert_and_return_r(!objects.empty(), false);

	const ComPtr<IShellItemArray> items = createShellItemArray(objects, UnresolvedPaths::Skip);
	if (!items)
		return false;

	ComPtr<IDataObject> data;
	if (FAILED(items->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data))) || !setPreferredDropEffect(*data.Get(), cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY))
	{
		qInfo() << "Failed to create the clipboard data for" << objects.size() << "items";
		return false;
	}

	if (const HRESULT result = retryWhileClipboardBusy([&data] { return OleSetClipboard(data.Get()); }); FAILED(result))
	{
		qInfo().nospace() << "OleSetClipboard failed with 0x" << Qt::hex << (uint32_t)result;
		return false;
	}

	// Never flushes a cut: the shell clears the clipboard after the move only while the data object is live
	if (cut)
		return true;

	// Copies the data to the OS, so it outlives this process
	// A failure is only logged: the objects can be pasted while the app runs
	if (const HRESULT result = retryWhileClipboardBusy([] { return OleFlushClipboard(); }); FAILED(result))
		qInfo().nospace() << "OleFlushClipboard failed with 0x" << Qt::hex << (uint32_t)result;
	return true;
}

std::wstring OsShell::toolTip(std::wstring itemPath)
{
	CO_INIT_HELPER(COINIT_APARTMENTTHREADED);

	std::replace(itemPath.begin(), itemPath.end(), '/', '\\');
	std::wstring tipString;
	PIDLIST_ABSOLUTE id = nullptr;
	if (FAILED(SHParseDisplayName(itemPath.c_str(), nullptr, &id, 0, nullptr)))
		id = simpleParsedIdList(itemPath.c_str());
	if (!id)
		return tipString;
	CItemIdListReleaser idReleaser (id);

	PCIDLIST_ABSOLUTE child = nullptr;
	ComPtr<IShellFolder> ifolder;
	HRESULT result = SHBindToParent(id, IID_IShellFolder, reinterpret_cast<void**>(ifolder.GetAddressOf()), &child);
	if (!SUCCEEDED(result) || !child)
		return tipString;

	ComPtr<IQueryInfo> iQueryInfo;
	if (SUCCEEDED(ifolder->GetUIObjectOf(nullptr, 1, &child, IID_IQueryInfo, nullptr, reinterpret_cast<void**>(iQueryInfo.GetAddressOf()))) && iQueryInfo)
	{
		LPWSTR lpszTip = nullptr;
		if (SUCCEEDED(iQueryInfo->GetInfoTip(0, &lpszTip)) && lpszTip)
		{
			tipString = lpszTip;
			CoTaskMemFree(lpszTip);
		}
	}

	std::replace(tipString.begin(), tipString.end(), '\r', '\n');
	return tipString;
}

namespace {

// Refuses the items that would be deleted permanently
class CTrashOnlySink final : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFileOperationProgressSink>
{
public:
	[[nodiscard]] bool hasRefusedItem() const noexcept { return _hasRefusedItem; }

	STDMETHODIMP PreDeleteItem(const DWORD flags, IShellItem*) override
	{
		if (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE)
			return S_OK;

		_hasRefusedItem = true;
		// Ends the whole operation. No success code skips the item: the shell deletes it then.
		return E_FAIL;
	}

	STDMETHODIMP StartOperations() override { return S_OK; }
	STDMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
	STDMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
	STDMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
	STDMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
	STDMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
	STDMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
	STDMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
	STDMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }
	STDMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
	STDMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
	STDMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
	STDMETHODIMP ResetTimer() override { return S_OK; }
	STDMETHODIMP PauseTimer() override { return S_OK; }
	STDMETHODIMP ResumeTimer() override { return S_OK; }

private:
	bool _hasRefusedItem = false;
};

[[nodiscard]] bool isUserCancellation(const HRESULT result) noexcept
{
	// When you close the system dialog with the title bar X rather than the cancel button inside the dialog
	static constexpr HRESULT UserCancelledAltError = 0x800704c7L;
	return result == COPYENGINE_E_USER_CANCELLED || result == UserCancelledAltError;
}

// sink: optional
HRESULT deleteThroughShell(const std::vector<std::wstring>& items, const DWORD flags, void* parentWindow, IFileOperationProgressSink* sink = nullptr)
{
	CO_INIT_HELPER(COINIT_APARTMENTTHREADED);

	assert_r(parentWindow);

	const ComPtr<IShellItemArray> iArray = createShellItemArray(items, UnresolvedPaths::Fail);
	if (!iArray)
		return E_FAIL;

	ComPtr<IFileOperation> iOperation;
	HRESULT result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_IFileOperation, reinterpret_cast<void**>(iOperation.GetAddressOf()));
	if (!SUCCEEDED(result) || !iOperation)
	{
		qInfo() << "CoCreateInstance(CLSID_FileOperation, 0, CLSCTX_ALL, IID_IFileOperation, (void**)&iOperation) failed";
		return E_FAIL;
	}

	if (sink)
	{
		// Without the sink, nothing would keep the items it refuses
		DWORD cookie = 0;
		if (const HRESULT adviseResult = iOperation->Advise(sink, &cookie); FAILED(adviseResult))
		{
			qInfo() << "Advise failed";
			return adviseResult;
		}
	}

	result = iOperation->DeleteItems(iArray.Get());
	if (!SUCCEEDED(result))
	{
		qInfo() << "DeleteItems failed";
		return result;
	}

	result = iOperation->SetOperationFlags(flags);
	if (!SUCCEEDED(result))
		qInfo() << "SetOperationFlags failed";

	result = iOperation->SetOwnerWindow(reinterpret_cast<HWND>(parentWindow));
	if (!SUCCEEDED(result))
		qInfo() << "SetOwnerWindow failed";

	result = iOperation->PerformOperations();
	if (!SUCCEEDED(result) && !isUserCancellation(result))
	{
		qInfo().nospace() << "PerformOperations failed with 0x" << Qt::hex << (uint32_t)result;
		if (result == COPYENGINE_E_REQUIRES_ELEVATION)
			qInfo() << "Elevation required";
	}

	return result;
}

} // namespace

bool OsShell::deleteItems(const std::vector<std::wstring>& items, bool moveToTrash, void * parentWindow)
{
	const HRESULT result = deleteThroughShell(items, moveToTrash ? FOF_ALLOWUNDO : FOF_WANTNUKEWARNING, parentWindow);
	return SUCCEEDED(result) || isUserCancellation(result);
}

bool OsShell::moveItemsToTrash(const std::vector<std::wstring>& items, void* parentWindow)
{
	// An operation per drive or network share: a refused item ends its operation
	std::map<QString, std::vector<std::wstring>> itemsByRoot;
	for (const std::wstring& item : items)
	{
		const QString path = QString::fromStdWString(item);
		itemsByRoot[path.first(absoluteRootLength(path)).toLower()].push_back(item);
	}

	// Without FOF_NOCONFIRMATION, the shell asks whether to delete permanently before the sink can refuse.
	// FOF_WANTNUKEWARNING keeps that question for an item that passes the sink and still cannot go to the trash.
	static constexpr DWORD flags = FOFX_RECYCLEONDELETE | FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;

	bool success = true;
	for (const auto& [root, itemsOfRoot] : itemsByRoot)
	{
		const auto sink = Microsoft::WRL::Make<CTrashOnlySink>();
		const HRESULT result = deleteThroughShell(itemsOfRoot, flags, parentWindow, sink.Get());
		if (isUserCancellation(result))
			break;
		if (FAILED(result) && !sink->hasRefusedItem())
			success = false;
	}
	return success;
}

bool OsShell::recycleBinContextMenu(void *parentWindow)
{
	CO_INIT_HELPER(COINIT_APARTMENTTHREADED);

	PIDLIST_ABSOLUTE idlist = nullptr;
	if (!SUCCEEDED(SHGetFolderLocation(nullptr, CSIDL_BITBUCKET, nullptr, 0, &idlist)))
		return false;

	CItemIdListReleaser idlistReleaser(idlist); // 'list' below points into it, so it must outlive the menu setup

	ComPtr<IShellFolder> iFolder;
	PCIDLIST_ABSOLUTE list = nullptr;
	HRESULT result = SHBindToParent(idlist, IID_IShellFolder, reinterpret_cast<void**>(iFolder.GetAddressOf()), &list);
	if (!SUCCEEDED(result) || !list || !iFolder)
		return false;

	ComPtr<IContextMenu> imenu;
	result = iFolder->GetUIObjectOf(reinterpret_cast<HWND>(parentWindow), 1u, &list, IID_IContextMenu, nullptr, reinterpret_cast<void**>(imenu.GetAddressOf()));
	if (!SUCCEEDED(result) || !imenu)
		return false;

	HMENU hMenu = CreatePopupMenu();
	if (!hMenu)
		return false;
	if (SUCCEEDED(imenu->QueryContextMenu(hMenu, 0, 1, 0x7FFF, CMF_NORMAL)))
	{
		POINT cursor{};
		::GetCursorPos(&cursor);
		int iCmd = TrackPopupMenuEx(hMenu, TPM_RETURNCMD, cursor.x, cursor.y, reinterpret_cast<HWND>(parentWindow), nullptr);
		if (iCmd > 0)
		{
			CMINVOKECOMMANDINFOEX info;
			::memset(&info, 0, sizeof(info));

			info.cbSize = sizeof(info);
			info.fMask = CMIC_MASK_UNICODE;
			info.hwnd = reinterpret_cast<HWND>(parentWindow);
			info.lpVerb  = MAKEINTRESOURCEA(iCmd - 1);
			info.lpVerbW = MAKEINTRESOURCEW(iCmd - 1);
			info.nShow = SW_SHOWNORMAL;
			imenu->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&info));
		}
	}
	DestroyMenu(hMenu);
	return true;
}

#elif defined __linux__ || defined __FreeBSD__ || defined __APPLE__

std::wstring OsShell::toolTip(std::wstring /*itemPath*/)
{
	return std::wstring();
}

#else
#error unsupported platform
#endif

#if defined __linux__ || defined __FreeBSD__
// Qt moves a file into the freedesktop.org trash by linking it there and unlinking the original, and reports success even when
// that unlink fails: the item then stays in place, and the trash holds a second link to it.
// Repeats the unlink, and removes the trash entry when it fails again. Returns the reason when the item stays in place.
[[nodiscard]] static std::optional<QString> completeFreedesktopTrashMove(const QString& originalPath, const QString& pathInTrash)
{
	const QByteArray original = QFile::encodeName(originalPath), trashed = QFile::encodeName(pathInTrash);
	struct stat originalStatus{}, trashedStatus{};
	if (::lstat(original.constData(), &originalStatus) != 0 || ::lstat(trashed.constData(), &trashedStatus) != 0)
		return {};
	// Another entry at the original path appeared after the move
	if (originalStatus.st_dev != trashedStatus.st_dev || originalStatus.st_ino != trashedStatus.st_ino)
		return {};

	if (::unlink(original.constData()) == 0)
		return {};

	const QString reason = qt_error_string(errno);
	::unlink(trashed.constData());
	// The trash spec pairs files/<name> with info/<name>.trashinfo
	const QFileInfo trashedItem{ pathInTrash };
	QFile::remove(QDir::cleanPath(trashedItem.absolutePath() + QStringLiteral("/../info/") + trashedItem.fileName() + QStringLiteral(".trashinfo")));
	return reason;
}

// A folder, not a link to one, that belongs to this user
static bool isOwnFolder(const QString& path)
{
	struct stat status{};
	return ::lstat(QFile::encodeName(path).constData(), &status) == 0 && S_ISDIR(status.st_mode) && status.st_uid == ::getuid();
}

QStringList OsShell::trashFolders(const QStringList& volumeRoots)
{
	QStringList folders;
	// Where QFile::moveToTrash puts the items of the home folder's volume
	if (const QString homeTrash = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) % QStringLiteral("/Trash"); QFileInfo{ homeTrash }.isDir())
		folders.push_back(homeTrash);

	const QString uid = QString::number(::getuid());
	for (const QString& volumeRoot : volumeRoots)
	{
		const QString root = withTrailingSeparator(volumeRoot);

		// A shared .Trash counts only as a folder with the sticky bit, not a link: anyone could have made it
		struct stat sharedTrash{};
		if (::lstat(QFile::encodeName(root % QStringLiteral(".Trash")).constData(), &sharedTrash) == 0 && S_ISDIR(sharedTrash.st_mode) && (sharedTrash.st_mode & S_ISVTX))
		{
			if (const QString userTrash = root % QStringLiteral(".Trash/") % uid; isOwnFolder(userTrash))
				folders.push_back(userTrash);
		}

		if (const QString userTrash = root % QStringLiteral(".Trash-") % uid; isOwnFolder(userTrash))
			folders.push_back(userTrash);
	}

	folders.removeDuplicates();
	return folders;
}

OsShell::TrashContents OsShell::trashContents(const QStringList& trashFolders)
{
	TrashContents contents;
	for (const QString& folder : trashFolders)
	{
		// QDir::System lists broken links too
		const QDir files{ folder % QStringLiteral("/files") };
		for (const QString& name : files.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
			contents.items.push_back(files.filePath(name));

		const QDir info{ folder % QStringLiteral("/info") };
		for (const QString& name : info.entryList({ QStringLiteral("*.trashinfo") }, QDir::Files | QDir::Hidden))
			contents.records.push_back(info.filePath(name));

		if (const QString folderSizes = folder % QStringLiteral("/directorysizes"); QFileInfo::exists(folderSizes))
			contents.records.push_back(folderSizes);
	}

	return contents;
}
#endif

std::vector<OsShell::TrashFailure> OsShell::moveItemsToTrashThroughQt(const QStringList& paths)
{
	std::vector<TrashFailure> failures;
	for (const QString& path : paths)
	{
		// Without a folder's trailing separator: Qt records the path as given for restoring the item
		const QString itemPath = path.size() > 1 && path.endsWith('/') ? path.chopped(1) : path;
		QFile item{ itemPath };
		if (!item.moveToTrash())
			failures.push_back({ .path = path, .reason = item.errorString() });
#if defined __linux__ || defined __FreeBSD__
		else if (const std::optional<QString> reason = completeFreedesktopTrashMove(itemPath, item.fileName())) // fileName() is now the path in the trash
			failures.push_back({ .path = path, .reason = *reason });
#endif
	}

	return failures;
}

bool OsShell::isInPath(const QString& fileName)
{
#ifdef _WIN32
	static constexpr char pathSeparator = ';';
#else
	static constexpr char pathSeparator = ':';
#endif
	const QString path = qEnvironmentVariable("PATH");
	const QStringList pathEntries = path.split(pathSeparator, Qt::SkipEmptyParts);
	for (const QString& pathEntry : pathEntries)
	{
		if (QFile::exists(pathEntry + '/' + fileName))
			return true;
	}

	return false;
}