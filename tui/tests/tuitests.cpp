// Submodule includes
#include "cterminalsession.h"
#include "link_helpers.hpp"
#include "qtcore_helpers/catch_qt.hpp"
#include "terminalinput.h"


DISABLE_COMPILER_WARNINGS
#include <QBuffer>
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QIODevice>
#include <QPoint>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRect>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#ifdef _WIN32
#include <Windows.h>
#endif

#include <algorithm>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

using namespace std::chrono_literals;
using namespace std::string_view_literals;
namespace Keys = TerminalKeys;
namespace Mouse = TerminalMouse;

namespace {

constexpr int screenRows = 30, screenColumns = 100;
// The layout at this size: the menu bar, the two panel windows, the hint row and the key row
constexpr int panelStatusRow = screenRows - 4, hintRow = screenRows - 2, keyRow = screenRows - 1;
constexpr int tabStripRow = 2, maxTabStripRows = 3; // While a side has more than one tab
constexpr int panelWidth = screenColumns / 2;

enum class Side { Left, Right };

// A panel's columns of a screen row, inside its frame
[[nodiscard]] QString panelPart(const QString& row, Side side)
{
	return row.mid(side == Side::Left ? 1 : panelWidth + 1, panelWidth - 2);
}

[[nodiscard]] QString panelStatus(const CTerminalScreen& screen, Side side = Side::Left)
{
	return panelPart(screen.row(panelStatusRow), side).trimmed();
}

// The status line is the current item's name, followed by two spaces and its details, if any
[[nodiscard]] bool cursorIsOn(const CTerminalScreen& screen, const QString& name, Side side = Side::Left)
{
	const QString status = panelStatus(screen, side);
	return status == name || status.startsWith(name + QStringLiteral("  "));
}

// True when rowPattern matches one of the panel's list rows, with the row's padding trimmed
[[nodiscard]] bool panelHasRowMatching(const CTerminalScreen& screen, const QRegularExpression& rowPattern, Side side = Side::Left)
{
	for (int row = 2; row < panelStatusRow; ++row)
	{
		if (rowPattern.match(panelPart(screen.row(row), side).trimmed()).hasMatch())
			return true;
	}
	return false;
}

// Matches the cells between two columns: spaces, and the separator line before the next column
const QString columnGap = QStringLiteral("[ ┆]+");

// A row shows a name whole, or with its extension in the Ext column
[[nodiscard]] bool panelLists(const CTerminalScreen& screen, const QString& name, Side side = Side::Left)
{
	const qsizetype dot = name.lastIndexOf(u'.');
	QString pattern = QRegularExpression::escape(name);
	if (dot > 0 && dot < name.size() - 1)
		pattern += u'|' + QRegularExpression::escape(name.left(dot)) + columnGap + QRegularExpression::escape(name.mid(dot + 1));
	return panelHasRowMatching(screen, QRegularExpression{ QStringLiteral("^(?:%1)(?:[ ┆]|$)").arg(pattern) }, side);
}

// The left panel's column header row: the one under the panel's top edge, or under its tab strip
[[nodiscard]] std::optional<int> columnHeaderRow(const CTerminalScreen& screen, int leftPanelWidth = panelWidth)
{
	for (int row = tabStripRow; row <= tabStripRow + maxTabStripRows; ++row)
	{
		if (screen.row(row).mid(1, leftPanelWidth - 2).trimmed().startsWith(QStringLiteral("Name")))
			return row;
	}
	return std::nullopt;
}

[[nodiscard]] QString quoted(const QString& text)
{
	return u'"' + text + u'"';
}

// A temporary folder holding the files a test works on, the settings and, on Unix, the home folder
class Sandbox
{
public:
	Sandbox()
	{
		REQUIRE(_root.isValid());
		for (const char* folder : { "home", "settings", "work", "other" })
			REQUIRE(QDir{ _root.path() }.mkpath(QString::fromLatin1(folder)));
	}

	[[nodiscard]] QString path(const QString& relativePath) const { return _root.filePath(relativePath); }
	[[nodiscard]] QString work(const QString& name) const { return path(QStringLiteral("work/") + name); }

	void createFile(const QString& relativePath, const QByteArray& content = "content") const
	{
		QFile file{ path(relativePath) };
		REQUIRE(file.open(QFile::WriteOnly));
		REQUIRE(file.write(content) == content.size());
	}

#ifndef _WIN32
	// FAT and exFAT refuse the permission change but mount every file executable
	void createScript(const QString& relativePath, const QByteArray& content) const
	{
		createFile(relativePath, content);
		QFile::setPermissions(path(relativePath), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
		REQUIRE(QFileInfo{ path(relativePath) }.isExecutable());
	}
#endif

private:
	QTemporaryDir _root{ QDir::tempPath() + QStringLiteral("/tui_test-XXXXXX") };
};

[[nodiscard]] QString testExecutable()
{
	return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
}

[[nodiscard]] QString fctermPath()
{
#ifdef _WIN32
	return QCoreApplication::applicationDirPath() + QStringLiteral("/fcterm.exe");
#else
	return QCoreApplication::applicationDirPath() + QStringLiteral("/fcterm");
#endif
}

// The command for an editor variable: this executable's stub mode, recording into recordPath.
// program: this executable or a copy of it
[[nodiscard]] QString recordingCommand(const QString& recordPath, const QString& program = testExecutable())
{
	return quoted(program) + QStringLiteral(" --record ") + quoted(QDir::toNativeSeparators(recordPath));
}

void requireScreen(CTerminalSession& session, const std::function<bool(const CTerminalScreen&)>& condition, const QString& expectation)
{
	if (session.waitFor(condition))
		return;

	const std::optional<int> exitCode = session.waitForExit(0ms);
	FAIL("Timed out waiting for " << expectation << (exitCode ? ", the program exited with code " + std::to_string(*exitCode) : std::string{})
		<< "\n" << session.screen().text());
}

void requireText(CTerminalSession& session, const QString& text)
{
	requireScreen(session, [&text](const CTerminalScreen& screen) { return screen.contains(text); }, quoted(text));
}

struct FctermStart
{
	std::map<QString, QString> variables; // More of fcterm's environment
	QString workingFolder; // The sandbox root when empty
	QStringList extraArguments;
	int columns = screenColumns;
	int rows = screenRows;
	bool sixel = false; // See CTerminalSession::Program
};

// fcterm with its settings in the sandbox and no editor or desktop of the user's.
// Returns once the key row's first item shows: the rest of that row can arrive in a later read.
[[nodiscard]] std::unique_ptr<CTerminalSession> startFcterm(const Sandbox& sandbox, const FctermStart& start = {})
{
	QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
	for (const char* variable : { "VISUAL", "EDITOR", "DISPLAY", "WAYLAND_DISPLAY", "SSH_CONNECTION", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME" })
		environment.remove(QString::fromLatin1(variable));
	environment.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
#ifndef _WIN32
	environment.insert(QStringLiteral("HOME"), sandbox.path(QStringLiteral("home")));
#ifdef __APPLE__
	environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("en_US.UTF-8"));
#else
	environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
#endif
#endif
	for (const auto& [name, value] : start.variables)
		environment.insert(name, value);

	CTerminalSession::Program program;
	program.path = fctermPath();
	program.arguments = QStringList{ QStringLiteral("--settings-dir"), QDir::toNativeSeparators(sandbox.path(QStringLiteral("settings"))) } + start.extraArguments;
	program.workingDir = start.workingFolder.isEmpty() ? sandbox.path({}) : start.workingFolder;
	program.environment = environment;
	program.sixel = start.sixel;

	auto session = std::make_unique<CTerminalSession>(program, start.rows, start.columns);
	REQUIRE(session->startError().isEmpty());
	requireText(*session, QStringLiteral("F2 Rename"));
	return session;
}

// The first screen row holding the text; -1 for none
[[nodiscard]] int rowWith(const CTerminalScreen& screen, const QString& text)
{
	for (int row = 0; row < screen.rows(); ++row)
	{
		if (screen.row(row).contains(text))
			return row;
	}
	return -1;
}

// Waits for a text prompt (textPrompt() in the app) whose label holds `label`, with the cursor in its input line.
// The input line is two rows under the label: the label must fit one row.
void requirePromptInput(CTerminalSession& session, const QString& label)
{
	requireScreen(session, [&label](const CTerminalScreen& screen) {
		const int labelRow = rowWith(screen, label);
		return labelRow >= 0 && screen.cursorRow() == labelRow + 2;
	}, quoted(label) + QStringLiteral(" with the cursor in its input line"));
}

// Shows `folder` in the focused panel. `entry` is a name in it to wait for.
void goTo(CTerminalSession& session, const QString& folder, const QString& entry, Side side = Side::Left)
{
	session.send(Keys::alt('d'));
	requirePromptInput(session, QStringLiteral("Folder:"));
	session.typeText(QDir::toNativeSeparators(folder));
	session.send(Keys::Enter);
	requireScreen(session, [&](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Folder:")) && panelLists(screen, entry, side); },
		QStringLiteral("%1 listed in %2").arg(entry, folder));
}

// Opens the search dialog and returns the name field's row, once the cursor is in that field
int openFindDialog(CTerminalSession& session)
{
	session.send(Keys::alt(Keys::F7));
	int nameRow = -1;
	requireScreen(session, [&nameRow](const CTerminalScreen& screen) {
		nameRow = rowWith(screen, QStringLiteral("Search for:"));
		return nameRow >= 0 && screen.cursorRow() == nameRow;
	}, QStringLiteral("the search dialog, with the cursor in the name field"));
	return nameRow;
}

// Opens the search dialog, searches for the name and waits for the status to show
void findByName(CTerminalSession& session, const QString& name, const QString& status)
{
	openFindDialog(session);
	session.typeText(name); // The name field's text starts selected, so this replaces it
	session.send(Keys::Enter);
	requireText(session, status);
}

void moveCursorTo(CTerminalSession& session, const QString& name)
{
	session.send(Keys::Home);
	requireScreen(session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("..")); }, QStringLiteral("the cursor on .."));
	while (!cursorIsOn(session.screen(), name))
	{
		const QString statusBefore = panelStatus(session.screen());
		session.send(Keys::Down);
		requireScreen(session, [&](const CTerminalScreen& screen) { return panelStatus(screen) != statusBefore; },
			QStringLiteral("the cursor to move on its way to %1").arg(name));
	}
}

// The screen row whose list entry starts with `name`; -1 for none
[[nodiscard]] int panelRowOf(const CTerminalScreen& screen, const QString& name, Side side = Side::Left)
{
	for (int row = 2; row < panelStatusRow; ++row)
	{
		if (panelPart(screen.row(row), side).trimmed().startsWith(name))
			return row;
	}
	return -1;
}

// Passes only while the focused left panel still lists firstItem right after [..]
void requireFolderNotEntered(CTerminalSession& session, const QString& firstItem)
{
	session.send(Keys::Home);
	requireScreen(session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("..")); }, QStringLiteral("the cursor on .."));
	session.send(Keys::Down);
	requireScreen(session, [&](const CTerminalScreen& screen) { return cursorIsOn(screen, firstItem); }, QStringLiteral("the cursor on ") + firstItem);
}

[[nodiscard]] QString canonical(const QString& path)
{
	return QFileInfo{ path }.canonicalFilePath();
}

// The stub's record: its working folder, then its arguments
[[nodiscard]] QStringList recordedLines(const QString& recordPath)
{
	QFile record{ recordPath };
	REQUIRE(record.open(QFile::ReadOnly));
	return QString::fromUtf8(record.readAll()).split(u'\n', Qt::SkipEmptyParts);
}

// Opens `file` in the sandbox's work folder with `key`, through the stub set as `variable`, and returns the stub's record.
// otherVariables: more of fcterm's environment
[[nodiscard]] QStringList recordedLaunch(const Sandbox& sandbox, const char* variable, const QString& file, std::string_view key, std::map<QString, QString> otherVariables = {},
	const QString& program = testExecutable())
{
	const QString recordPath = sandbox.path(QStringLiteral("record.txt"));
	otherVariables[QString::fromLatin1(variable)] = recordingCommand(recordPath, program);
	auto session = startFcterm(sandbox, { .variables = otherVariables });
	goTo(*session, sandbox.work({}), file);
	moveCursorTo(*session, file);
	session->send(key);
	requireScreen(*session, [&](const CTerminalScreen&) { return QFile::exists(recordPath); }, QStringLiteral("the stub's record"));
	return recordedLines(recordPath);
}

void requireRecordedLaunch(const QStringList& record, const QString& expectedFile)
{
	REQUIRE(record.size() == 2);
	CHECK(canonical(record[0].mid(4)) == canonical(QFileInfo{ expectedFile }.path()));
	CHECK(canonical(record[1].mid(4)) == canonical(expectedFile));
}

// The viewer covers the menu bar and the panels: its text starts under the window's top edge, and its status row is above the bottom edge
constexpr int viewerFirstRow = 1, viewerStatusRow = screenRows - 4;

// The viewer's key bar shows once the viewer is open
void requireViewer(CTerminalSession& session)
{
	requireText(session, QStringLiteral("Esc Close"));
}

// Must wait until the viewer closes: see TerminalKeys::Escape
void closeViewer(CTerminalSession& session)
{
	session.send(Keys::Escape);
	requireScreen(session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Esc Close")); }, QStringLiteral("the viewer closed"));
}

// Opens the file in the sandbox's work folder with F3
void openInViewer(CTerminalSession& session, const Sandbox& sandbox, const QString& name)
{
	goTo(session, sandbox.work({}), name);
	moveCursorTo(session, name);
	session.send(Keys::F3);
	requireViewer(session);
}

void requireViewerStatus(CTerminalSession& session, const QString& text)
{
	requireScreen(session, [&text](const CTerminalScreen& screen) { return screen.row(viewerStatusRow).contains(text); }, quoted(text) + QStringLiteral(" in the viewer's status row"));
}

// Searches with the viewer's find dialog, typing into its text field once the cursor is there. toggleRegex: the option keeps its last state otherwise.
void findInViewer(CTerminalSession& session, const QString& text, const bool toggleRegex = false)
{
	session.send(Keys::ctrl('f'));
	requireScreen(session, [](const CTerminalScreen& screen) {
		const int textRow = rowWith(screen, QStringLiteral("Text:"));
		return textRow >= 0 && screen.cursorRow() == textRow;
	}, QStringLiteral("the find dialog, with the cursor in its text field"));
	session.typeText(text); // The field's text starts selected, so this replaces it
	if (toggleRegex)
		session.send(Keys::alt('g'));
	session.send(Keys::Enter);
}

// The image with EXIF orientation 6, which turns it a quarter clockwise: Qt's JPEG writer stores no orientation
[[nodiscard]] QByteArray jpegTurnedByExif(const QImage& image)
{
	QByteArray jpeg;
	QBuffer buffer{ &jpeg };
	REQUIRE(buffer.open(QIODevice::WriteOnly));
	REQUIRE(image.save(&buffer, "JPEG"));
	// APP1 after the start marker: the Exif header, a big-endian TIFF header, and one IFD holding only the orientation
	static constexpr char app1[] = "\xFF\xE1\x00\x22" "Exif\0\0" "MM\x00\x2A\x00\x00\x00\x08" "\x00\x01" "\x01\x12\x00\x03\x00\x00\x00\x01\x00\x06\x00\x00" "\x00\x00\x00\x00";
	jpeg.insert(2, app1, sizeof(app1) - 1);
	return jpeg;
}

// A red image in work/name
void createImage(const Sandbox& sandbox, const QString& name, const int width, const int height)
{
	QImage image{ width, height, QImage::Format_RGB32 };
	image.fill(Qt::red);
	REQUIRE(image.save(sandbox.work(name)));
}

} // namespace

TEST_CASE("Image loading reads PNG and JPEG and applies the EXIF orientation; it refuses SVG with or without text and whatever the file's extension", "[tui]")
{
	const Sandbox sandbox;
	QImage image{ 16, 8, QImage::Format_RGB32 };
	image.fill(Qt::red);
	REQUIRE(image.save(sandbox.work(QStringLiteral("image.png"))));
	REQUIRE(image.save(sandbox.work(QStringLiteral("image.jpg"))));
	sandbox.createFile(QStringLiteral("work/turned.jpg"), jpegTurnedByExif(image));
	const QByteArray svgStart = R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="8"><rect width="16" height="8" fill="red"/>)";
	sandbox.createFile(QStringLiteral("work/plain.svg"), svgStart + "</svg>");
	sandbox.createFile(QStringLiteral("work/text.svg"), svgStart + R"(<text y="8">Hi</text></svg>)");
	sandbox.createFile(QStringLiteral("work/text-svg.png"), svgStart + R"(<text y="8">Hi</text></svg>)");

	struct LoadResult
	{
		int exitCode = -1; // -1 for a crash
		QString output;
	};
	const auto load = [&sandbox](const QString& name) {
		QProcess fcterm;
		fcterm.start(fctermPath(), { QStringLiteral("--test-load-image"), sandbox.work(name) });
		REQUIRE(fcterm.waitForFinished(30'000));
		return LoadResult{ fcterm.exitStatus() == QProcess::NormalExit ? fcterm.exitCode() : -1,
			QString::fromUtf8(fcterm.readAllStandardOutput() + fcterm.readAllStandardError()).trimmed() };
	};

	for (const char* name : { "image.png", "image.jpg" })
	{
		INFO(name);
		const LoadResult result = load(QString::fromLatin1(name));
		CHECK(result.exitCode == 0);
		CHECK(result.output == QStringLiteral("16x8"));
	}
	const LoadResult turned = load(QStringLiteral("turned.jpg"));
	CHECK(turned.exitCode == 0);
	CHECK(turned.output == QStringLiteral("8x16"));
	for (const char* name : { "plain.svg", "text.svg", "text-svg.png" })
	{
		INFO(name);
		const LoadResult result = load(QString::fromLatin1(name));
		CHECK(result.exitCode == 1);
		CHECK(result.output == QStringLiteral("SVG images are not supported"));
	}
}

TEST_CASE("The status rows show all of their keys in 80 columns", "[tui]")
{
	const Sandbox sandbox;
	auto session = startFcterm(sandbox, { .columns = 80 });
	requireScreen(*session, [](const CTerminalScreen& screen) { return screen.row(keyRow).contains(QStringLiteral("F10 Menu")); }, QStringLiteral("the key row's last item"));
	CHECK(session->screen().row(hintRow).contains(QStringLiteral("Shift-F2 Batch rename")));
	CHECK(session->screen().row(hintRow).contains(QStringLiteral("Alt-X Exit")));
	CHECK(session->screen().row(keyRow).contains(QStringLiteral("F2 Rename")));
	CHECK(session->screen().row(keyRow).contains(QStringLiteral("F8 Delete")));
}

TEST_CASE("A click on a key bar item runs its command; a click between items runs none", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/existing.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("existing.txt"));
	moveCursorTo(*session, QStringLiteral("existing.txt"));

	const QString keys = session->screen().row(keyRow);
	const QString rename = QStringLiteral("F2 Rename");
	// In the gap after F2's item: renaming would open a modal prompt, and the click on F7 would then not reach the panel
	session->send(Mouse::leftClick((int)(keys.indexOf(rename) + rename.size()), keyRow));
	session->send(Mouse::leftClick((int)keys.indexOf(QStringLiteral("Folder")), keyRow));
	requirePromptInput(*session, QStringLiteral("Name of the new folder"));
}

TEST_CASE("A click on a hint runs its command", "[tui]")
{
	const Sandbox sandbox;
	auto session = startFcterm(sandbox);
	session->send(Mouse::leftClick((int)session->screen().row(hintRow).indexOf(QStringLiteral("Go to")), hintRow));
	requirePromptInput(*session, QStringLiteral("Folder:"));
}

TEST_CASE("Alt+X exits with code 0", "[tui]")
{
	const Sandbox sandbox;
	auto session = startFcterm(sandbox);
	session->send(Keys::alt('x'));
	CHECK(session->waitForExit() == 0);
}

TEST_CASE("Ctrl+C on the main screen exits with code 0", "[tui]")
{
	const Sandbox sandbox;
	auto session = startFcterm(sandbox);
	session->send(Keys::ctrl('c'));
	CHECK(session->waitForExit() == 0);
}

TEST_CASE("Ctrl+C closes a dialog and fcterm keeps running", "[tui]")
{
	const Sandbox sandbox;
	auto session = startFcterm(sandbox);
	session->send(Keys::F7);
	requirePromptInput(*session, QStringLiteral("Name of the new folder"));
	session->send(Keys::ctrl('c'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Name of the new folder")) && screen.contains(QStringLiteral("F2 Rename")); },
		QStringLiteral("the dialog closed"));
	session->send(Keys::F7);
	requirePromptInput(*session, QStringLiteral("Name of the new folder"));
}

TEST_CASE("Ctrl+C closes the filter line and fcterm keeps running", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"));
	sandbox.createFile(QStringLiteral("work/b.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));
	session->send(Keys::ctrl('f'));
	session->typeText(QStringLiteral("a*"));
	requireScreen(*session, [](const CTerminalScreen& screen) { return !panelLists(screen, QStringLiteral("b.txt")); }, QStringLiteral("b.txt filtered out"));
	session->send(Keys::ctrl('c'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelLists(screen, QStringLiteral("b.txt")); }, QStringLiteral("the filter closed"));
	session->send(Keys::F7);
	requirePromptInput(*session, QStringLiteral("Name of the new folder"));
}

TEST_CASE("F7 creates a folder and puts the cursor on it", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/existing.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("existing.txt"));

	session->send(Keys::F7);
	requirePromptInput(*session, QStringLiteral("Name of the new folder"));
	session->typeText(QStringLiteral("created"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("created")); }, QStringLiteral("the cursor on the new folder"));
	CHECK(QFileInfo{ sandbox.work(QStringLiteral("created")) }.isDir());
}

TEST_CASE("Shift+F7 creates a file and puts the cursor on it", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/existing.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("existing.txt"));

	session->send(Keys::shift(Keys::F7));
	requirePromptInput(*session, QStringLiteral("Name of the new file"));
	session->typeText(QStringLiteral("created.txt"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("created.txt")); }, QStringLiteral("the cursor on the new file"));
	CHECK(QFileInfo{ sandbox.work(QStringLiteral("created.txt")) }.isFile());
}

TEST_CASE("F2 onto an existing name asks before replacing it", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"), "first");
	sandbox.createFile(QStringLiteral("work/b.txt"), "second");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));
	moveCursorTo(*session, QStringLiteral("a.txt"));

	session->send(Keys::F2);
	requirePromptInput(*session, QStringLiteral("New name for"));
	session->typeText(QStringLiteral("b.txt"));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("already exists"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("b.txt")) && !panelLists(screen, QStringLiteral("a.txt")); },
		QStringLiteral("b.txt alone, under the cursor"));

	QFile replaced{ sandbox.work(QStringLiteral("b.txt")) };
	REQUIRE(replaced.open(QFile::ReadOnly));
	CHECK(replaced.readAll() == "first");
}

TEST_CASE("Shift+F2 renames the selected files by a mask numbering them in the panel's order; Undo restores their names", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"));
	sandbox.createFile(QStringLiteral("work/b.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("b.txt"));
	session->send("*"sv);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(QStringLiteral("2 files, 0 folders selected")); },
		QStringLiteral("both files selected"));

	session->send(Keys::shift(Keys::F2));
	requireScreen(*session, [](const CTerminalScreen& screen) {
		const int maskRow = rowWith(screen, QStringLiteral("Name mask:"));
		return maskRow >= 0 && screen.cursorRow() == maskRow;
	}, QStringLiteral("the batch rename dialog, with the cursor in the name mask"));
	session->typeText(QStringLiteral("x[C]")); // The mask starts selected, so this replaces it
	requireText(*session, QStringLiteral("x2.txt"));

	const auto filesAre = [&sandbox](std::initializer_list<const char*> names) {
		return std::ranges::all_of(names, [&sandbox](const char* name) { return QFile::exists(sandbox.work(QString::fromLatin1(name))); });
	};
	session->send(Keys::alt('r'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return filesAre({ "x1.txt", "x2.txt" }) && screen.contains(QStringLiteral("Renamed")); },
		QStringLiteral("a.txt and b.txt renamed to x1.txt and x2.txt"));

	session->send(Keys::alt('u'));
	requireScreen(*session, [&](const CTerminalScreen&) { return filesAre({ "a.txt", "b.txt" }); }, QStringLiteral("the names restored"));

	session->send(Keys::Escape);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Name mask:")) && panelLists(screen, QStringLiteral("a.txt")); },
		QStringLiteral("the dialog closed, the panel listing a.txt"));
}

TEST_CASE("Shift+F8 deletes permanently after confirmation", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/keep.txt"));
	sandbox.createFile(QStringLiteral("work/remove.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("remove.txt"));
	moveCursorTo(*session, QStringLiteral("remove.txt"));

	session->send(Keys::shift(Keys::F8));
	requireText(*session, QStringLiteral("permanently?"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !panelLists(screen, QStringLiteral("remove.txt")); }, QStringLiteral("remove.txt gone from the panel"));
	CHECK_FALSE(QFile::exists(sandbox.work(QStringLiteral("remove.txt"))));
	CHECK(QFile::exists(sandbox.work(QStringLiteral("keep.txt"))));
}

TEST_CASE("Enter does nothing in a question without a default action; Space presses the focused Skip", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/locked.txt"));
#ifndef _WIN32
	if (filesystemIsFatFamily(sandbox.work({})))
	{
		WARN("This filesystem has no permission bits: test skipped");
		return;
	}
#endif
	const QString locked = sandbox.work(QStringLiteral("locked.txt"));
	REQUIRE(QFile::setPermissions(locked, QFile::ReadOwner | QFile::ReadUser | QFile::ReadGroup | QFile::ReadOther));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("locked.txt"));
	moveCursorTo(*session, QStringLiteral("locked.txt"));

	session->send(Keys::shift(Keys::F8));
	requireText(*session, QStringLiteral("permanently?"));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("The file is read-only."));

	// Had Enter answered, Space would reach the panel and select the file
	session->send(Keys::Enter);
	session->send(" "sv);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("The file is read-only.")); }, QStringLiteral("the question answered"));
	CHECK(QFile::exists(locked));

	// The status row shows Home's result only after Space was handled, and a selection would replace the name there
	session->send(Keys::Home);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("..")) || panelStatus(screen).contains(QStringLiteral("selected")); },
		QStringLiteral("Home handled"));
	CHECK_FALSE(panelStatus(session->screen()).contains(QStringLiteral("selected")));
}

TEST_CASE("F5 copies into the other panel's folder", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/copied.txt"), "copied content");
	sandbox.createFile(QStringLiteral("other/resident.txt"));
	auto session = startFcterm(sandbox);
	session->send(Keys::Tab);
	goTo(*session, sandbox.path(QStringLiteral("other")), QStringLiteral("resident.txt"), Side::Right);
	session->send(Keys::Tab);
	goTo(*session, sandbox.work({}), QStringLiteral("copied.txt"));
	moveCursorTo(*session, QStringLiteral("copied.txt"));

	session->send(Keys::F5);
	requireText(*session, QStringLiteral("to:"));
	session->send(Keys::Enter);
	const QString copy = sandbox.path(QStringLiteral("other/copied.txt"));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return QFileInfo{ copy }.size() == 14 && panelLists(screen, QStringLiteral("copied.txt"), Side::Right); },
		QStringLiteral("the copy in the right panel"));
}

TEST_CASE("F5 copies at once when the GUI's copy/move confirmation is off; Shift+F5 still asks", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/first.txt"));
	sandbox.createFile(QStringLiteral("work/second.txt"));
	sandbox.createFile(QStringLiteral("other/resident.txt"));
	{
		QSettings settings{ sandbox.path(QStringLiteral("settings/GitHubSoft/File Commander.ini")), QSettings::IniFormat };
		settings.setValue(QStringLiteral("Operations/CopyMove/AskForConfirmation"), false);
	}
	auto session = startFcterm(sandbox);
	session->send(Keys::Tab);
	goTo(*session, sandbox.path(QStringLiteral("other")), QStringLiteral("resident.txt"), Side::Right);
	session->send(Keys::Tab);
	goTo(*session, sandbox.work({}), QStringLiteral("first.txt"));

	moveCursorTo(*session, QStringLiteral("first.txt"));
	session->send(Keys::F5);
	// A prompt would wait for Enter, and the copy would not arrive
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelLists(screen, QStringLiteral("first.txt"), Side::Right); }, QStringLiteral("the copy without a prompt"));

	moveCursorTo(*session, QStringLiteral("second.txt"));
	session->send(Keys::shift(Keys::F5));
	requireText(*session, QStringLiteral("to:"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelLists(screen, QStringLiteral("second.txt"), Side::Right); }, QStringLiteral("the copy after the prompt"));
}

TEST_CASE("Alt+F7 finds files by name under the panel's folder; Enter on a result goes to it", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("sub")));
	sandbox.createFile(QStringLiteral("work/sub/needle.txt"));
	sandbox.createFile(QStringLiteral("work/hay.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("hay.txt"));

	findByName(*session, QStringLiteral("needle"), QStringLiteral("Search completed, 1 item found"));
	// Relative to the folder searched in, in the panel's columns, with the date to the second
	const QString sizeText = QString::number(QFileInfo{ sandbox.work(QStringLiteral("sub/needle.txt")) }.size()); // Below 1 K: in bytes
	const QRegularExpression resultRow{ QRegularExpression::escape(QDir::toNativeSeparators(QStringLiteral("sub/needle"))) + columnGap + QStringLiteral("txt") +
		columnGap + sizeText + columnGap + QStringLiteral("\\d\\d [A-Z][a-z]{2} '\\d\\d \\d\\d:\\d\\d:\\d\\d") };
	const auto showsResultRow = [&resultRow](const CTerminalScreen& screen) {
		for (int row = 0; row < screenRows; ++row)
		{
			if (resultRow.match(screen.row(row)).hasMatch())
				return true;
		}
		return false;
	};
	CHECK(showsResultRow(session->screen()));
	CHECK(session->screen().contains(QDir::toNativeSeparators(sandbox.work(QStringLiteral("sub/needle.txt"))))); // The one under the cursor, in full

	session->send(Keys::Enter); // The results have the focus once the search completes
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Search for:")) && cursorIsOn(screen, QStringLiteral("needle.txt")); },
		QStringLiteral("the cursor on the result, in its folder"));

	// The dialog opens again with the results
	openFindDialog(*session);
	CHECK(session->screen().contains(QStringLiteral("Search completed, 1 item found")));
	CHECK(showsResultRow(session->screen()));
}

TEST_CASE("A click on a column title takes the search results through ascending / descending / arrival order", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/needle_a.txt"), "the larger file");
	sandbox.createFile(QStringLiteral("work/needle_b.txt"), "small");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("needle_a.txt"));
	findByName(*session, QStringLiteral("needle"), QStringLiteral("Search completed, 2 items found"));

	const int headerRow = rowWith(session->screen(), QStringLiteral("Name"));
	REQUIRE(headerRow >= 0);
	CHECK_FALSE(session->screen().row(headerRow).contains(QStringLiteral("↑")));
	const bool largerArrivedFirst = rowWith(session->screen(), QStringLiteral("needle_a")) < rowWith(session->screen(), QStringLiteral("needle_b"));
	const auto requireSorted = [&](const QString& title, const QString& firstRow, const QString& secondRow) {
		requireScreen(*session, [&](const CTerminalScreen& screen) {
			const int first = rowWith(screen, firstRow);
			return screen.row(headerRow).contains(title) && first >= 0 && first < rowWith(screen, secondRow);
		}, QStringLiteral("\"%1\" in the header, %2 above %3").arg(title, firstRow, secondRow));
	};
	const auto clickTitle = [&](const QString& title) { session->send(Mouse::leftClick((int)session->screen().row(headerRow).indexOf(title), headerRow)); };
	const QString larger = QStringLiteral("needle_a"), smaller = QStringLiteral("needle_b");

	clickTitle(QStringLiteral("Name"));
	requireSorted(QStringLiteral("Name ↑"), larger, smaller);
	// The click on Name reverses the order only if the right click on Size left the sorting on Name
	session->send(Mouse::rightClick((int)session->screen().row(headerRow).indexOf(QStringLiteral("Size")), headerRow));
	clickTitle(QStringLiteral("Name"));
	requireSorted(QStringLiteral("Name ↓"), smaller, larger);

	clickTitle(QStringLiteral("Name"));
	requireScreen(*session, [&](const CTerminalScreen& screen) {
		const QString header = screen.row(headerRow);
		const int largerRow = rowWith(screen, larger), smallerRow = rowWith(screen, smaller);
		return !header.contains(u'↑') && !header.contains(u'↓') && largerRow >= 0 && smallerRow >= 0 && (largerRow < smallerRow) == largerArrivedFirst;
	}, QStringLiteral("no arrow, and the results in arrival order"));

	clickTitle(QStringLiteral("Size"));
	requireSorted(QStringLiteral("Size ↑"), smaller, larger);
	clickTitle(QStringLiteral("Size"));
	requireSorted(QStringLiteral("Size ↓"), larger, smaller);
}

TEST_CASE("Search results in arrival order keep the cursor and the view on the newest one", "[tui]")
{
	const Sandbox sandbox;
	for (int i = 0; i < 40; ++i) // More than the list shows
		sandbox.createFile(QStringLiteral("work/needle_%1.txt").arg(i, 2, 10, QLatin1Char{ '0' }));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("needle_00.txt"));
	findByName(*session, QStringLiteral("needle"), QStringLiteral("Search completed, 40 items found"));

	// Under the list: the current result's path, then the status
	const CTerminalScreen& screen = session->screen();
	const int statusRow = rowWith(screen, QStringLiteral("Search completed"));
	const QRegularExpressionMatch current = QRegularExpression{ QStringLiteral("needle_\\d\\d(?=\\.txt)") }.match(screen.row(statusRow - 1));
	REQUIRE(current.hasMatch());
	CHECK(screen.row(statusRow - 2).contains(current.captured()));
}

TEST_CASE("Ctrl+F5 sorts the search results by a column that a narrow terminal hides", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/needle.txt"));
	// Wide enough for the dialog's fields, too narrow for the Date column
	auto session = startFcterm(sandbox, { .workingFolder = sandbox.work({}), .columns = 58 });
	findByName(*session, QStringLiteral("needle"), QStringLiteral("Search completed"));

	const int headerRow = rowWith(session->screen(), QStringLiteral("Name"));
	REQUIRE(headerRow >= 0);
	CHECK_FALSE(session->screen().row(headerRow).contains(QStringLiteral("Date")));
	session->send(Keys::ctrl(Keys::F5));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return screen.row(headerRow).contains(QStringLiteral("Date ↑")); }, QStringLiteral("the Date title"));
}

TEST_CASE("The search dialog's controls stay whole and apart in a narrow terminal", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/needle.txt"));
	for (const int columns : { 69, 68, 51 })
	{
		INFO(columns << " columns");
		auto session = startFcterm(sandbox, { .workingFolder = sandbox.work({}), .columns = columns });
		const int nameRow = openFindDialog(*session);
		requireText(*session, QStringLiteral("Send to panel"));

		const CTerminalScreen& screen = session->screen();
		const int contentsOptionsRow = nameRow + 5, searchInRow = nameRow + 7, buttonsRow = columns >= 69 ? searchInRow : searchInRow + 2;
		CHECK(screen.row(nameRow + 1).contains(QStringLiteral("Case sensitive")));
		CHECK(screen.row(nameRow + 2).contains(QStringLiteral("Folders")));
		CHECK(screen.row(contentsOptionsRow).contains(QStringLiteral("Case sensitive")));
		CHECK(screen.row(searchInRow).contains(QStringLiteral("Search in:")));
		CHECK(screen.row(buttonsRow).contains(QStringLiteral("Search ")));
		CHECK(screen.row(buttonsRow).contains(QStringLiteral("Send to panel")));

		session->typeText(QStringLiteral("needle"));
		session->send(Keys::Enter);
		requireScreen(*session, [](const CTerminalScreen& shown) {
			const int headerRow = rowWith(shown, QStringLiteral("Name"));
			return headerRow >= 0 && shown.row(headerRow + 1).contains(QStringLiteral("needle"));
		}, QStringLiteral("the result under the column titles"));
	}
}

TEST_CASE("A terminal below the search dialog's minimum size clips it instead of overlapping its controls", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/hay.txt"));

	{
		auto narrow = startFcterm(sandbox, { .workingFolder = sandbox.work({}), .columns = 40 });
		const int nameRow = openFindDialog(*narrow);
		requireText(*narrow, QStringLiteral("Exclude folders:"));
		CHECK_FALSE(narrow->screen().row(nameRow + 7).contains(QStringLiteral("Send")));
		CHECK(narrow->screen().row(nameRow + 9).contains(QStringLiteral("Search ")));
	}

	// The desktop ends at the dialog's Exclude folders row: the menu bar, the hint line and the status line take three rows
	auto shortTerminal = startFcterm(sandbox, { .workingFolder = sandbox.work({}), .rows = 14 });
	const int nameRow = openFindDialog(*shortTerminal);
	requireText(*shortTerminal, QStringLiteral("Exclude folders:"));
	CHECK(shortTerminal->screen().row(nameRow + 7).contains(QStringLiteral("Send to panel")));
	CHECK(shortTerminal->screen().row(nameRow + 8).contains(QStringLiteral("Exclude folders:")));
}

TEST_CASE("A sort keeps the cursor on its search result and lasts through the next search", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/needle_a.txt"), "the largest of the three");
	sandbox.createFile(QStringLiteral("work/needle_b.txt"), "small");
	sandbox.createFile(QStringLiteral("work/needle_c.txt"), "a middle size");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("needle_a.txt"));
	findByName(*session, QStringLiteral("needle"), QStringLiteral("Search completed, 3 items found"));

	// The full names below show only in the current result's path: the rows split off the extension
	session->send(Keys::ctrl(Keys::F6));
	requireText(*session, QStringLiteral("needle_b.txt"));
	session->send(Keys::Down);
	session->send(Keys::Down);
	requireText(*session, QStringLiteral("needle_a.txt"));

	// The reverse order puts the cursor's item on top: Down reaches the middle one only from there
	session->send(Keys::ctrl(Keys::F6));
	session->send(Keys::Down);
	requireText(*session, QStringLiteral("needle_c.txt"));

	sandbox.createFile(QStringLiteral("work/needle_d.txt"), "the largest of the four files by far");
	session->send(Keys::Escape);
	requireScreen(*session, [](const CTerminalScreen& shown) { return !shown.contains(QStringLiteral("Search for:")); }, QStringLiteral("the search dialog closed"));
	findByName(*session, QStringLiteral("needle"), QStringLiteral("Search completed, 4 items found"));
	const CTerminalScreen& screen = session->screen();
	CHECK(rowWith(screen, QStringLiteral("Size ↓")) >= 0);
	const int largestRow = rowWith(screen, QStringLiteral("needle_d"));
	CHECK((largestRow >= 0 && largestRow < rowWith(screen, QStringLiteral("needle_a"))));
}

TEST_CASE("F3 on a search result shows it in the viewer; Esc returns to the results", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("sub")));
	sandbox.createFile(QStringLiteral("work/sub/viewed.txt"), "the viewed contents");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("sub"));

	findByName(*session, QStringLiteral("viewed"), QStringLiteral("Search completed, 1 item found"));
	session->send(Keys::F3);
	requireViewer(*session);
	requireText(*session, QStringLiteral("the viewed contents"));
	session->send(Keys::Escape);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("the viewed contents")) && screen.contains(QStringLiteral("Search completed, 1 item found")); },
		QStringLiteral("the search results again"));
}

TEST_CASE("Alt+F7 starts with the name last searched; in the next session too", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/needle.txt"));
	{
		auto session = startFcterm(sandbox);
		goTo(*session, sandbox.work({}), QStringLiteral("needle.txt"));
		findByName(*session, QStringLiteral("needle"), QStringLiteral("Search completed, 1 item found"));
		session->send(Keys::Escape);
		requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Search for:")); }, QStringLiteral("the dialog closed"));
		session->send(Keys::alt('x'));
		REQUIRE(session->waitForExit() == 0);
	}

	auto session = startFcterm(sandbox);
	const int nameRow = openFindDialog(*session);
	CHECK(session->screen().row(nameRow).contains(QStringLiteral("needle")));
}

TEST_CASE("Alt+F7 skips the folders in the Exclude folders field; the field starts with its last text in the next session", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("kept")));
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("skipped")));
	sandbox.createFile(QStringLiteral("work/kept/needle.txt"));
	sandbox.createFile(QStringLiteral("work/skipped/needle.txt"));
	{
		auto session = startFcterm(sandbox);
		goTo(*session, sandbox.work({}), QStringLiteral("kept"));

		const int nameRow = openFindDialog(*session), excludedRow = rowWith(session->screen(), QStringLiteral("Exclude folders:"));
		session->send(Keys::alt('e'));
		requireScreen(*session, [excludedRow](const CTerminalScreen& screen) { return screen.cursorRow() == excludedRow; }, QStringLiteral("the cursor in the Exclude folders field"));
		session->typeText(QStringLiteral("skipped"));
		session->send(Keys::alt('f'));
		requireScreen(*session, [nameRow](const CTerminalScreen& screen) { return screen.cursorRow() == nameRow; }, QStringLiteral("the cursor in the name field"));
		session->typeText(QStringLiteral("needle"));
		session->send(Keys::Enter);
		requireText(*session, QStringLiteral("Search completed, 1 item found"));
		CHECK(session->screen().contains(QDir::toNativeSeparators(QStringLiteral("kept/needle.txt"))));

		session->send(Keys::Escape);
		requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Search for:")); }, QStringLiteral("the dialog closed"));
		session->send(Keys::alt('x'));
		REQUIRE(session->waitForExit() == 0);
	}

	auto session = startFcterm(sandbox);
	openFindDialog(*session);
	CHECK(session->screen().row(rowWith(session->screen(), QStringLiteral("Exclude folders:"))).contains(QStringLiteral("skipped")));
}

TEST_CASE("Alt+F7 without partial match matches whole names; it says when the contents regex is invalid", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/needle.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("needle.txt"));

	const int nameRow = openFindDialog(*session);
	REQUIRE(session->screen().contains(QStringLiteral("[X] Partial match")));
	const auto focusName = [&] {
		session->send(Keys::alt('f'));
		requireScreen(*session, [nameRow](const CTerminalScreen& screen) { return screen.cursorRow() == nameRow; }, QStringLiteral("the cursor in the name field"));
	};
	session->send(Keys::alt('p'));
	requireText(*session, QStringLiteral("[ ] Partial match"));
	focusName();
	session->typeText(QStringLiteral("needle"));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("Search completed, 0 items found"));
	session->typeText(QStringLiteral(".txt"));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("Search completed, 1 item found"));

	session->send(Keys::alt('o'));
	requireScreen(*session, [nameRow](const CTerminalScreen& screen) { return screen.cursorRow() > nameRow; }, QStringLiteral("the cursor in the contents field"));
	session->typeText(QStringLiteral("("));
	session->send(Keys::alt('r'));
	requireText(*session, QStringLiteral("[X] Regex"));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("The contents pattern is not a valid regular expression"));
}

TEST_CASE("Alt+F7 finds files by their contents", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/apple.txt"), "a red fruit");
	sandbox.createFile(QStringLiteral("work/banana.txt"), "a yellow fruit");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("apple.txt"));

	const int nameRow = openFindDialog(*session);
	session->send(Keys::alt('o')); // The field's label key
	requireScreen(*session, [nameRow](const CTerminalScreen& screen) { return screen.cursorRow() != nameRow; }, QStringLiteral("the cursor in the contents field"));
	session->typeText(QStringLiteral("yellow"));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("Search completed, 1 item found"));
	CHECK(session->screen().contains(QStringLiteral("banana.txt")));
	CHECK_FALSE(session->screen().contains(QStringLiteral("apple.txt"))); // The dialog covers the panels

	// A letter typed in the results stays there: the check boxes take theirs without Alt from a view that leaves them
	session->send("r"sv);
	session->send(Keys::alt('f'));
	requireScreen(*session, [nameRow](const CTerminalScreen& screen) { return screen.cursorRow() == nameRow; }, QStringLiteral("the cursor back in the name field"));
	CHECK(session->screen().contains(QStringLiteral("[ ] Regex")));
}

TEST_CASE("Alt+F7 copes with searches too long for Turbo Vision's field history", "[tui]")
{
	const Sandbox sandbox;
	// The GUI saves any length: an entry holds every item selected for a search
	{
		const QString longEntry = QStringList(40, sandbox.work(QStringLiteral("folder"))).join(QStringLiteral("; "));
		QSettings settings{ sandbox.path(QStringLiteral("settings/GitHubSoft/File Commander.ini")), QSettings::IniFormat };
		settings.setValue(QStringLiteral("FileSearchDialog/Ui/RootFolder"), QStringList{ longEntry, sandbox.work({}) });
	}
	// Selected, their paths make a "Search in" text over 1 KiB, with the needle in the last of them
	for (int i = 0; i < 40; ++i)
		REQUIRE(QDir{ sandbox.work({}) }.mkdir(QStringLiteral("folder-%1").arg(i, 2, 10, QChar{ u'0' })));
	sandbox.createFile(QStringLiteral("work/folder-39/needle.txt"));

	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("folder-00"));
	session->send("*"sv);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(QStringLiteral("0 files, 40 folders selected")); },
		QStringLiteral("every folder selected"));

	openFindDialog(*session);
	session->typeText(QStringLiteral("needle"));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("Search completed, 1 item found"));
	CHECK(session->screen().contains(QStringLiteral("needle.txt")));

	session->send(Keys::Escape);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Search for:")); }, QStringLiteral("the dialog closed"));
	session->send(Keys::alt('x'));
	CHECK(session->waitForExit() == 0);
}

TEST_CASE("Send to panel lists the search results in the panel; Ctrl+G goes to a result's folder", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("sub")));
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("other")));
	sandbox.createFile(QStringLiteral("work/sub/needle.txt"));
	sandbox.createFile(QStringLiteral("work/other/needle.md"));
	sandbox.createFile(QStringLiteral("work/hay.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("hay.txt"));

	findByName(*session, QStringLiteral("needle"), QStringLiteral("Search completed, 2 items found"));
	session->send(Keys::alt('n'));
	// Shown relative to the folder holding them all
	const QString inSub = QDir::toNativeSeparators(QStringLiteral("sub/needle.txt")), inOther = QDir::toNativeSeparators(QStringLiteral("other/needle.md"));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Search for:")) && panelLists(screen, inSub) && panelLists(screen, inOther); },
		QStringLiteral("both results in the panel"));
	CHECK_FALSE(panelLists(session->screen(), QStringLiteral("hay.txt")));
	CHECK(session->screen().contains(QStringLiteral("Search results: ")));

	session->send(Keys::Home); // Sorted by extension: md first
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("needle.md")); }, QStringLiteral("the cursor on needle.md"));
	session->send(Keys::ctrl('g'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return !panelLists(screen, inSub) && cursorIsOn(screen, QStringLiteral("needle.md")); },
		QStringLiteral("the cursor on needle.md in its folder"));
	CHECK_FALSE(session->screen().contains(QStringLiteral("Search results")));
}

TEST_CASE("Ctrl+S hides and shows hidden files", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/visible.txt"));
#ifdef _WIN32
	const QString hiddenName = QStringLiteral("hidden.txt");
	sandbox.createFile(QStringLiteral("work/") + hiddenName);
	REQUIRE(SetFileAttributesW((const wchar_t*)QDir::toNativeSeparators(sandbox.work(hiddenName)).utf16(), FILE_ATTRIBUTE_HIDDEN));
#else
	const QString hiddenName = QStringLiteral(".hidden.txt");
	sandbox.createFile(QStringLiteral("work/") + hiddenName);
#endif
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), hiddenName);

	session->send(Keys::ctrl('s'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return !panelLists(screen, hiddenName) && panelLists(screen, QStringLiteral("visible.txt")); },
		QStringLiteral("the hidden file gone"));
	session->send(Keys::ctrl('s'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return panelLists(screen, hiddenName); }, QStringLiteral("the hidden file back"));
}

TEST_CASE("Ctrl+L shows the occupied space of the current item; Esc closes it; Enter on one of the largest files goes to it", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("sub")));
	sandbox.createFile(QStringLiteral("work/sub/big.bin"), QByteArray(2000, 'x'));
	sandbox.createFile(QStringLiteral("work/sub/small.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("sub"));
	moveCursorTo(*session, QStringLiteral("sub"));

	session->send(Keys::ctrl('l'));
	// The buttons are below the dialog's text, so they arrive after it
	requireScreen(*session, [](const CTerminalScreen& screen) {
		const int buttonsRow = rowWith(screen, QStringLiteral("Close"));
		return buttonsRow >= 0 && screen.row(buttonsRow).contains(QStringLiteral("Go to")); // The hint row also holds "Go to"
	}, QStringLiteral("the dialog's buttons"));
	CHECK(session->screen().contains(QStringLiteral("Largest files (2):")));
	CHECK(session->screen().contains(QStringLiteral("Files: 2")));
	CHECK(session->screen().contains(QStringLiteral("Folders: 1"))); // The folder itself

	session->send(Keys::Escape);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Largest files")); }, QStringLiteral("the dialog closed"));
	CHECK(cursorIsOn(session->screen(), QStringLiteral("sub")));

	session->send(Keys::ctrl('l'));
	requireText(*session, QStringLiteral("Largest files (2):"));
	session->send(Keys::Enter); // The cursor starts on the largest
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Largest files")) && cursorIsOn(screen, QStringLiteral("big.bin")); },
		QStringLiteral("the cursor on big.bin, in its folder"));
	CHECK(panelLists(session->screen(), QStringLiteral("small.txt")));
}

TEST_CASE("Alt+F12 lists the folders visited with the cursor on the one before the current folder; Enter goes there", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/in-work.txt"));
	sandbox.createFile(QStringLiteral("other/in-other.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("in-work.txt"));
	goTo(*session, sandbox.path(QStringLiteral("other")), QStringLiteral("in-other.txt"));

	session->send(Keys::alt(Keys::F12));
	requireText(*session, QStringLiteral("Folder history"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Folder history")) && panelLists(screen, QStringLiteral("in-work.txt")); },
		QStringLiteral("the panel back in the work folder"));
}

TEST_CASE("Ctrl+D adds the current folder to the favorites; Enter on a favorite goes there", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/in-work.txt"));
	sandbox.createFile(QStringLiteral("other/in-other.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("in-work.txt"));

	session->send(Keys::ctrl('d'));
	requireText(*session, QStringLiteral("Add folder"));
	session->send(Keys::Insert);
	requirePromptInput(*session, QStringLiteral("Name for"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Name for")) && screen.contains(QStringLiteral("Add folder")); },
		QStringLiteral("the favorites again, after the name prompt"));
	session->send(Keys::Escape);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Add folder")); }, QStringLiteral("the favorites closed"));

	goTo(*session, sandbox.path(QStringLiteral("other")), QStringLiteral("in-other.txt"));
	session->send(Keys::ctrl('d'));
	requireText(*session, QStringLiteral("Add folder"));
	session->send(Keys::Enter); // The cursor starts on the only favorite
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Add folder")) && panelLists(screen, QStringLiteral("in-work.txt")); },
		QStringLiteral("the panel in the favorite folder"));
}

TEST_CASE("In the favorites - F7 creates a group; Enter opens it; Backspace leaves it; F2 renames it; Del removes it", "[tui]")
{
	const Sandbox sandbox;
	auto session = startFcterm(sandbox);

	session->send(Keys::ctrl('d'));
	requireText(*session, QStringLiteral("Add folder"));
	session->send(Keys::F7);
	requirePromptInput(*session, QStringLiteral("Name of the new group"));
	session->typeText(QStringLiteral("projects"));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("▸ projects"));

	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("Favorites ▸ projects"));
	session->send(Keys::Insert);
	requirePromptInput(*session, QStringLiteral("Name for"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Name for")) && screen.contains(QStringLiteral("Favorites ▸ projects")); },
		QStringLiteral("the folder added in the group"));

	session->send(Keys::Backspace);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Favorites ▸ projects")) && screen.contains(QStringLiteral("▸ projects")); },
		QStringLiteral("the top level, with the cursor on the group"));

	session->send(Keys::F2);
	requirePromptInput(*session, QStringLiteral("Name:"));
	session->typeText(QStringLiteral("renamed")); // The name starts selected, so this replaces it
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("▸ renamed"));

	session->send(Keys::Delete);
	requireText(*session, QStringLiteral("and everything in it?"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("▸ renamed")) && screen.contains(QStringLiteral("Add folder")); },
		QStringLiteral("the group removed"));
}

TEST_CASE("In the favorites - F2 and Enter do nothing on a separator; Del removes it", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/in-work.txt"));
	sandbox.createFile(QStringLiteral("other/in-other.txt"));
	{
		// CFavoriteLocations' format: the item count, then each item's kind (0 location, 2 separator), and a location's name and path
		QByteArray favorites;
		QDataStream stream{ &favorites, QIODevice::WriteOnly };
		stream.setVersion(QDataStream::Qt_6_0);
		stream << quint32{ 2 } << quint8{ 2 } << quint8{ 0 } << QStringLiteral("work") << sandbox.work({});
		QSettings settings{ sandbox.path(QStringLiteral("settings/GitHubSoft/File Commander.ini")), QSettings::IniFormat };
		settings.setValue(QStringLiteral("Internal/Core/FavoriteLocations"), favorites);
	}
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.path(QStringLiteral("other")), QStringLiteral("in-other.txt"));

	session->send(Keys::ctrl('d'));
	requireText(*session, QStringLiteral("Add folder"));
	// The cursor starts on the separator. Had F2 or Enter opened a prompt or closed the dialog, Del would not reach the dialog.
	// Del follows Enter at once: a default-button press lagging behind Enter would close the confirmation Del opens.
	session->send(Keys::F2);
	session->send(Keys::Enter);
	session->send(Keys::Delete);
	requireText(*session, QStringLiteral("Remove the separator?"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Remove the separator?")) && screen.contains(QStringLiteral("Add folder")); },
		QStringLiteral("the separator removed"));

	session->send(Keys::Enter); // On "work" now
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Add folder")) && panelLists(screen, QStringLiteral("in-work.txt")); },
		QStringLiteral("the panel in the favorite folder"));
}

TEST_CASE("Ctrl+B lists every file below the folder in one list; Backspace returns to the folder", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("sub")));
	sandbox.createFile(QStringLiteral("work/sub/deep.txt"));
	sandbox.createFile(QStringLiteral("work/top.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("top.txt"));

	session->send(Keys::ctrl('b'));
	const QString deep = QDir::toNativeSeparators(QStringLiteral("sub/deep.txt")); // Relative to the folder
	requireScreen(*session, [&](const CTerminalScreen& screen) { return panelLists(screen, deep) && panelLists(screen, QStringLiteral("top.txt")) && !panelLists(screen, QStringLiteral("sub")); },
		QStringLiteral("the files of the folder and its subfolder, without the subfolder"));

	session->send(Keys::Backspace);
	requireScreen(*session, [&](const CTerminalScreen& screen) { return !panelLists(screen, deep) && panelLists(screen, QStringLiteral("sub")); },
		QStringLiteral("the folder listed again"));
}

TEST_CASE("Ctrl+Home puts the cursor on the first file after the folders", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("a-folder")));
	sandbox.createFile(QStringLiteral("work/b-file.txt"));
	sandbox.createFile(QStringLiteral("work/c-file.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("b-file.txt"));

	session->send(Keys::ctrl(Keys::Home));
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("b-file.txt")); }, QStringLiteral("the cursor on b-file.txt"));
}

TEST_CASE("Calculate each folder's size shows every folder's size in the Size column", "[tui]")
{
	const Sandbox sandbox;
	for (const char* folder : { "first", "second" })
		REQUIRE(QDir{ sandbox.work({}) }.mkpath(QString::fromLatin1(folder)));
	sandbox.createFile(QStringLiteral("work/first/f.bin"), QByteArray(100, 'x'));
	sandbox.createFile(QStringLiteral("work/second/g.bin"), QByteArray(200, 'x'));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("second"));

	session->send(Keys::alt('o'));
	requireText(*session, QStringLiteral("Calculate each folder"));
	session->send("z"sv);
	for (const auto& [name, sizeText] : { std::pair{ "first", "100" }, std::pair{ "second", "200" } })
	{
		const QRegularExpression rowPattern{ QStringLiteral("^%1%3%2(?:[ ┆]|$)").arg(QLatin1String(name), QLatin1String(sizeText), columnGap) };
		requireScreen(*session, [&](const CTerminalScreen& screen) { return panelHasRowMatching(screen, rowPattern); },
			QStringLiteral("%1 listed with the size %2").arg(QLatin1String(name), QLatin1String(sizeText)));
	}
}

TEST_CASE("Compare files by contents compares the current file with the file of its name on the other side; it says whether they are identical", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"), QByteArray("same"));
	sandbox.createFile(QStringLiteral("other/a.txt"), QByteArray("same"));
	auto session = startFcterm(sandbox);
	session->send(Keys::Tab);
	// The cursor on .. or on a.txt: the comparison takes other/a.txt either way
	goTo(*session, sandbox.path(QStringLiteral("other")), QStringLiteral("a.txt"), Side::Right);
	session->send(Keys::Tab);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));
	moveCursorTo(*session, QStringLiteral("a.txt"));

	const auto compare = [&session](const QString& verdict) {
		session->send(Keys::alt('o'));
		requireText(*session, QStringLiteral("Compare files by contents"));
		session->send("f"sv);
		requireText(*session, verdict);
		session->send(Keys::Enter);
		requireScreen(*session, [&verdict](const CTerminalScreen& screen) { return !screen.contains(verdict); }, QStringLiteral("the message closed"));
	};

	compare(QStringLiteral("IDENTICAL"));
	sandbox.createFile(QStringLiteral("other/a.txt"), QByteArray("diff")); // The same size
	compare(QStringLiteral("DIFFERENT"));
}

TEST_CASE("Compare folders lists the differences; goes to one in the panel holding it; lists them again from a folder below; Refresh compares again", "[tui]")
{
	const Sandbox sandbox;
	for (const char* side : { "work", "other" })
	{
		REQUIRE(QDir{ sandbox.path(QString::fromLatin1(side)) }.mkpath(QStringLiteral("sub")));
		sandbox.createFile(QString::fromLatin1(side) + QStringLiteral("/same.txt"));
		sandbox.createFile(QString::fromLatin1(side) + QStringLiteral("/changed.txt"), QByteArray(side));
	}
	sandbox.createFile(QStringLiteral("work/left-only.txt"));
	sandbox.createFile(QStringLiteral("work/sub/deep.txt"));
	sandbox.createFile(QStringLiteral("other/right-only.txt"));
	auto session = startFcterm(sandbox);
	session->send(Keys::Tab);
	goTo(*session, sandbox.path(QStringLiteral("other")), QStringLiteral("right-only.txt"), Side::Right);
	session->send(Keys::Tab);
	goTo(*session, sandbox.work({}), QStringLiteral("left-only.txt"));

	const auto openComparison = [&session](const QString& summary) {
		session->send(Keys::alt('o'));
		requireText(*session, QStringLiteral("Compare folders"));
		session->send("o"sv);
		requireText(*session, summary);
	};
	const QString fourDifferences = QStringLiteral("Differences: 4. Identical files: 1.");
	openComparison(fourDifferences);
	// The list rows can arrive in a later read than the summary above them
	for (const auto& [name, status] : { std::pair{ "changed.txt", "Different" }, std::pair{ "left-only.txt", "Only on the left" },
		std::pair{ "right-only.txt", "Only on the right" }, std::pair{ "deep.txt", "Only on the left" } })
	{
		requireScreen(*session, [&](const CTerminalScreen& now) {
			const int row = rowWith(now, QString::fromLatin1(name));
			return row >= 0 && now.row(row).contains(QLatin1String(status));
		}, QStringLiteral("%1 listed as %2").arg(QLatin1String(name), QLatin1String(status)));
	}

	// The cursor starts on the first difference; sub/deep.txt is the last
	for (int i = 0; i < 3; ++i)
		session->send(Keys::Down);
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& now) { return !now.contains(QStringLiteral("Folder comparison")) && cursorIsOn(now, QStringLiteral("deep.txt")); },
		QStringLiteral("the left panel in sub, on deep.txt"));

	// Below the compared folder: the same list, with the cursor where it was
	openComparison(fourDifferences);
	session->send(Keys::Up);
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& now) { return !now.contains(QStringLiteral("Folder comparison")) && cursorIsOn(now, QStringLiteral("right-only.txt"), Side::Right); },
		QStringLiteral("the right panel on right-only.txt"));

	sandbox.createFile(QStringLiteral("work/new.txt"));
	openComparison(fourDifferences);
	session->send(Keys::alt('r'));
	requireText(*session, QStringLiteral("Differences: 5. Identical files: 1."));
	session->send(Keys::Escape);
	requireScreen(*session, [](const CTerminalScreen& now) { return !now.contains(QStringLiteral("Folder comparison")); }, QStringLiteral("the comparison closed"));
}

TEST_CASE("+ and - select and deselect by pattern", "[tui]")
{
	const Sandbox sandbox;
	for (const char* name : { "a.txt", "b.txt", "c.doc" })
		sandbox.createFile(QStringLiteral("work/") + QString::fromLatin1(name));
	REQUIRE(QDir{ sandbox.work({}) }.mkdir(QStringLiteral("sub")));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("c.doc"));

	const auto requireStatus = [&](const QString& status) {
		requireScreen(*session, [&](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(status); }, quoted(status));
	};
	// The input line starts with "*", all of it selected, so the typed pattern replaces it
	const auto applyPattern = [&](std::string_view key, const QString& pattern) {
		session->send(key);
		requirePromptInput(*session, QStringLiteral("Names matching"));
		session->typeText(pattern);
		session->send(Keys::Enter);
	};

	applyPattern("+", QStringLiteral("?.txt"));
	requireStatus(QStringLiteral("2 files, 0 folders selected"));
	applyPattern("-", QStringLiteral("b*"));
	requireStatus(QStringLiteral("1 files, 0 folders selected"));

	session->send("+"sv);
	requireText(*session, QStringLiteral("Files only"));
	session->send(Keys::alt('f'));
	requireText(*session, QStringLiteral("[X] Files only"));
	session->send(Keys::Enter);
	requireStatus(QStringLiteral("3 files, 0 folders selected"));

	session->send("+"sv);
	requireText(*session, QStringLiteral("Names matching"));
	session->send(Keys::Enter);
	requireStatus(QStringLiteral("3 files, 1 folders selected"));
}

TEST_CASE("= selects the files with the current file's extension", "[tui]")
{
	const Sandbox sandbox;
	for (const char* name : { "a.txt", "b.txt", "c.doc" })
		sandbox.createFile(QStringLiteral("work/") + QString::fromLatin1(name));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("c.doc"));
	moveCursorTo(*session, QStringLiteral("b.txt"));

	session->send("="sv);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(QStringLiteral("2 files, 0 folders selected")); },
		QStringLiteral("the two .txt files selected"));
}

TEST_CASE("F10 and Alt+letter open the menus; their commands act on the focused panel", "[tui]")
{
	const Sandbox sandbox;
	for (const char* name : { "a.txt", "b.txt", "c.doc" })
		sandbox.createFile(QStringLiteral("work/") + QString::fromLatin1(name));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("c.doc"));

	session->send(Keys::F10);
	session->send(Keys::Down);
	requireText(*session, QStringLiteral("Copy paths"));
	session->send(Keys::Escape);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Copy paths")); }, QStringLiteral("the File menu closed"));

	session->send(Keys::alt('s'));
	requireText(*session, QStringLiteral("Invert selection"));
	session->send("i"sv);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(QStringLiteral("3 files, 0 folders selected")); },
		QStringLiteral("every file selected"));
}

#if !defined _WIN32 && !defined __APPLE__ // On macOS the command goes to a folder outside the sandbox
TEST_CASE("Tools > Install 'fcterm' command links fcterm in the home folder and names a folder missing from PATH", "[tui]")
{
	const Sandbox sandbox;
	auto session = startFcterm(sandbox);

	session->send(Keys::alt('o'));
	requireText(*session, QStringLiteral("Install 'fcterm' command"));
	session->send("i"sv);
	requireText(*session, QStringLiteral("Link created"));
	requireText(*session, QStringLiteral("is not on PATH"));
	CHECK(QFileInfo{ sandbox.path(QStringLiteral("home/.local/bin/fcterm")) }.symLinkTarget() == QFileInfo{ fctermPath() }.canonicalFilePath());
}
#endif

TEST_CASE("A colour theme chosen in View > Theme is marked there; in the next session too; Esc keeps the theme", "[tui]")
{
	const Sandbox sandbox;
	// The dialog's last text is its Cancel button
	const auto openThemeList = [](CTerminalSession& session) {
		session.send(Keys::alt('v'));
		requireText(session, QStringLiteral("Theme..."));
		session.send("t"sv);
		requireText(session, QStringLiteral("Cancel"));
	};
	const auto requireThemeListClosed = [](CTerminalSession& session) {
		requireScreen(session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Classic blue")); }, QStringLiteral("the theme list closed"));
	};
	{
		auto session = startFcterm(sandbox);
		openThemeList(*session);
		CHECK(session->screen().contains(QStringLiteral("☾ • Classic blue")));
		session->send(Keys::Down);
		session->send(Keys::Enter);
		requireThemeListClosed(*session);

		openThemeList(*session);
		CHECK(session->screen().contains(QStringLiteral("• Dark")));
		CHECK_FALSE(session->screen().contains(QStringLiteral("• Classic blue")));
		session->send(Keys::Down);
		session->send(Keys::Escape);
		requireThemeListClosed(*session);

		openThemeList(*session);
		CHECK(session->screen().contains(QStringLiteral("• Dark")));
		CHECK_FALSE(session->screen().contains(QStringLiteral("• Deep teal")));
		session->send(Keys::Escape);
		requireThemeListClosed(*session);
		session->send(Keys::alt('x'));
		REQUIRE(session->waitForExit() == 0);
	}

	auto session = startFcterm(sandbox);
	openThemeList(*session);
	CHECK(session->screen().contains(QStringLiteral("• Dark")));
	CHECK_FALSE(session->screen().contains(QStringLiteral("• Classic blue")));

	session->send(Keys::ctrl(Keys::PageDown));
	requireText(*session, QStringLiteral("☼   Two inks"));
}

TEST_CASE("Tabs open / switch with their own filter / close", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"));
	sandbox.createFile(QStringLiteral("other/b.txt"));
	sandbox.createFile(QStringLiteral("other/c.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));

	static constexpr int filterRow = panelStatusRow - 2; // Above the status line's blank row
	const auto tabStrip = [](const CTerminalScreen& screen) { return panelPart(screen.row(tabStripRow), Side::Left); };
	const auto filterLine = [](const CTerminalScreen& screen) { return panelPart(screen.row(filterRow), Side::Left).trimmed(); };

	session->send(Keys::ctrl('t'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return tabStrip(screen).count(QStringLiteral(" work ")) == 2; }, QStringLiteral("two tabs"));
	goTo(*session, sandbox.path(QStringLiteral("other")), QStringLiteral("b.txt"));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return tabStrip(screen).contains(QStringLiteral(" work  other ")); }, QStringLiteral("the tabs named"));

	session->send(Keys::ctrl('f'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return screen.cursorRow() == filterRow; }, QStringLiteral("the cursor in the filter line"));
	session->typeText(QStringLiteral("b*"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !panelLists(screen, QStringLiteral("c.txt")); }, QStringLiteral("c.txt filtered out"));

	session->send(Keys::ctrl(Keys::PageUp));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return panelLists(screen, QStringLiteral("a.txt")) && filterLine(screen) != QStringLiteral("b*"); },
		QStringLiteral("the previous tab, unfiltered"));
	session->send(Keys::alt('2'));
	requireScreen(*session, [&](const CTerminalScreen& screen) {
		return panelLists(screen, QStringLiteral("b.txt")) && !panelLists(screen, QStringLiteral("c.txt")) && filterLine(screen) == QStringLiteral("b*");
	}, QStringLiteral("the second tab with its filter"));

	session->send(Keys::ctrl('w'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return panelLists(screen, QStringLiteral("a.txt")) && !tabStrip(screen).contains(QStringLiteral(" other ")); },
		QStringLiteral("the other tab closed"));
}

TEST_CASE("Alt+I opens the folder in a new tab on the other side with the same sorting; ends the quick view there; moves the focus there", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"), "the contents");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));
	session->send(Keys::ctrl(Keys::F6));
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelPart(screen.row(tabStripRow), Side::Left).contains(QStringLiteral("Size ↑")); },
		QStringLiteral("the left panel sorted by size"));
	moveCursorTo(*session, QStringLiteral("a.txt"));
	session->send(Keys::ctrl('q'));
	requireText(*session, QStringLiteral("the contents"));

	session->send(Keys::alt('i'));
	requireScreen(*session, [](const CTerminalScreen& screen) {
		return panelPart(screen.row(tabStripRow), Side::Right).contains(QStringLiteral(" work "))
			&& panelPart(screen.row(tabStripRow + 1), Side::Right).contains(QStringLiteral("Size ↑"))
			&& panelLists(screen, QStringLiteral("a.txt"), Side::Right) && cursorIsOn(screen, QStringLiteral(".."), Side::Right);
	}, QStringLiteral("the work tab on the right, sorted by size"));
	CHECK_FALSE(session->screen().contains(QStringLiteral("the contents")));
	CHECK(columnHeaderRow(session->screen()) == tabStripRow); // No new tab on the left

	session->send(Keys::Down);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("a.txt"), Side::Right); }, QStringLiteral("the cursor moved on the right"));
}

TEST_CASE("The column header shows the sorting; Ctrl+F6 or a click on a title changes it", "[tui]")
{
	const Sandbox sandbox;
	auto session = startFcterm(sandbox);
	const auto requireHeaderShows = [&](const QString& text) {
		requireScreen(*session, [&](const CTerminalScreen& screen) {
			const std::optional<int> row = columnHeaderRow(screen);
			return row && panelPart(screen.row(*row), Side::Left).contains(text);
		}, QStringLiteral("the column header to show \"%1\"").arg(text));
	};

	requireHeaderShows(QStringLiteral("Ext ↑")); // The core's default sorting
	requireHeaderShows(QStringLiteral("Size"));

	session->send(Keys::ctrl(Keys::F6));
	requireHeaderShows(QStringLiteral("Size ↑"));
	session->send(Keys::ctrl(Keys::F6));
	requireHeaderShows(QStringLiteral("Size ↓"));

	const int headerRow = *columnHeaderRow(session->screen());
	session->send(Mouse::leftClick((int)session->screen().row(headerRow).indexOf(QStringLiteral("Name")), headerRow)); // The first one is the left panel's
	requireHeaderShows(QStringLiteral("Name ↑"));
}

TEST_CASE("A narrow panel drops columns but never the sorted one", "[tui]")
{
	static constexpr int narrowScreenColumns = 60, narrowPanelWidth = narrowScreenColumns / 2;
	const Sandbox sandbox;
	auto session = startFcterm(sandbox, { .columns = narrowScreenColumns });
	const auto header = [](const CTerminalScreen& screen) {
		const std::optional<int> row = columnHeaderRow(screen, narrowPanelWidth);
		return row ? screen.row(*row).mid(1, narrowPanelWidth - 2) : QString{};
	};

	requireScreen(*session, [&](const CTerminalScreen& screen) { return header(screen).contains(QStringLiteral("Ext ↑")); }, QStringLiteral("the Ext title"));
	CHECK(!header(session->screen()).contains(QStringLiteral("Size")));
	CHECK(!header(session->screen()).contains(QStringLiteral("Date")));

	session->send(Keys::ctrl(Keys::F5));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return header(screen).contains(QStringLiteral("Date ↑")); }, QStringLiteral("the Date title"));
	CHECK(!header(session->screen()).contains(QStringLiteral("Ext")));
	CHECK(!header(session->screen()).contains(QStringLiteral("Size")));
}

TEST_CASE("The Size column shows bytes below 1K; otherwise the largest binary unit reached", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/bytes.txt"), QByteArray(1023, 'x'));
	sandbox.createFile(QStringLiteral("work/kib.txt"), QByteArray(1536, 'x'));
	sandbox.createFile(QStringLiteral("work/tens.txt"), QByteArray(12345, 'x'));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("bytes.txt"));

	for (const auto& [baseName, sizeText] : { std::pair{ "bytes", "1023" }, std::pair{ "kib", "1.5K" }, std::pair{ "tens", "12K" } })
	{
		const QRegularExpression rowPattern{ QStringLiteral("^%1%3txt%3%2(?:[ ┆]|$)").arg(QLatin1String(baseName), QRegularExpression::escape(QLatin1String(sizeText)), columnGap) };
		requireScreen(*session, [&](const CTerminalScreen& screen) { return panelHasRowMatching(screen, rowPattern); },
			QStringLiteral("%1.txt listed with the size %2").arg(QLatin1String(baseName), QLatin1String(sizeText)));
	}
}

TEST_CASE("Space selects the item under the cursor and moves the cursor to the next one", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("folder")));
	sandbox.createFile(QStringLiteral("work/folder/inside.txt"));
	sandbox.createFile(QStringLiteral("work/a.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));
	session->send(Keys::Home);
	session->send(Keys::Down);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("folder")); }, QStringLiteral("the cursor on the folder"));

	session->send(" "sv);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(QStringLiteral("0 files, 1 folders selected")); },
		QStringLiteral("the folder selected"));
	// Selects a.txt, not the folder again: the cursor moved
	session->send(" "sv);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(QStringLiteral("1 files, 1 folders selected")); },
		QStringLiteral("the folder and a.txt selected"));
}

TEST_CASE("Space on '..' shows the parent folder's size in its row and the status line", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("sub")));
	sandbox.createFile(QStringLiteral("work/sub/f.bin"), QByteArray(100, 'x'));
	sandbox.createFile(QStringLiteral("work/g.bin"), QByteArray(200, 'x'));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work(QStringLiteral("sub")), QStringLiteral("f.bin"));
	session->send(Keys::Home);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("..")); }, QStringLiteral("the cursor on .."));

	session->send(" "sv);
	const QRegularExpression rowPattern{ QStringLiteral("^\\.\\.%1%2(?:[ ┆]|$)").arg(columnGap, QStringLiteral("300")) };
	requireScreen(*session, [&](const CTerminalScreen& screen) { return panelHasRowMatching(screen, rowPattern); }, QStringLiteral("[..] listed with the size 300"));
	session->send(Keys::Home);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(QStringLiteral("..  300")); },
		QStringLiteral("the size of [..] in the status line"));
}

TEST_CASE("The status line shows the listing's totals", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("listed/sub")));
	sandbox.createFile(QStringLiteral("work/listed/a.bin"), QByteArray(100, 'x'));
	sandbox.createFile(QStringLiteral("work/listed/b.bin"), QByteArray(200, 'x'));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work(QStringLiteral("listed")), QStringLiteral("a.bin"));

	requireText(*session, QStringLiteral("2 files, 1 folders, 300"));
}

TEST_CASE("A refresh adds and removes rows where they sort and keeps the cursor on its item", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/bbb.txt"));
	sandbox.createFile(QStringLiteral("work/ccc.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("ccc.txt"));
	moveCursorTo(*session, QStringLiteral("ccc.txt"));

	sandbox.createFile(QStringLiteral("work/aaa.txt"));
	requireScreen(*session, [](const CTerminalScreen& screen) {
		const int addedRow = panelRowOf(screen, QStringLiteral("aaa")), nextRow = panelRowOf(screen, QStringLiteral("bbb"));
		return addedRow >= 0 && addedRow < nextRow && cursorIsOn(screen, QStringLiteral("ccc.txt"));
	}, QStringLiteral("aaa.txt listed above bbb.txt, with the cursor still on ccc.txt"));

	REQUIRE(QFile::remove(sandbox.work(QStringLiteral("bbb.txt"))));
	requireScreen(*session, [](const CTerminalScreen& screen) {
		return panelRowOf(screen, QStringLiteral("aaa")) >= 0 && panelRowOf(screen, QStringLiteral("bbb")) < 0 && cursorIsOn(screen, QStringLiteral("ccc.txt"));
	}, QStringLiteral("bbb.txt gone, with the cursor still on ccc.txt"));
}

TEST_CASE("A double click on a row activates it; in the focused panel and in the other one", "[tui][double-click]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("folder")));
	sandbox.createFile(QStringLiteral("work/folder/inside.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("folder"));

	const bool otherPanelFocused = GENERATE(false, true);
	if (otherPanelFocused)
		session->send(Keys::Tab);

	const QString click = Mouse::leftClick(5, panelRowOf(session->screen(), QStringLiteral("folder")));
	session->send(click + click);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelLists(screen, QStringLiteral("inside.txt")); }, QStringLiteral("the folder entered"));
}

TEST_CASE("A double click below the last row moves the cursor there and activates nothing", "[tui][double-click]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("folder")));
	sandbox.createFile(QStringLiteral("work/folder/inside.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("folder"));

	const QString click = Mouse::leftClick(5, panelRowOf(session->screen(), QStringLiteral("folder")) + 2);
	session->send(click + click);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("folder")); }, QStringLiteral("the cursor on the last row"));
	requireFolderNotEntered(*session, QStringLiteral("folder"));
}

TEST_CASE("A right double click on a row activates nothing", "[tui][double-click]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("folder")));
	sandbox.createFile(QStringLiteral("work/folder/inside.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("folder"));

	const QString click = Mouse::rightClick(5, panelRowOf(session->screen(), QStringLiteral("folder")));
	session->send(click + click);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("folder")); }, QStringLiteral("the cursor on the folder"));
	requireFolderNotEntered(*session, QStringLiteral("folder"));
}

TEST_CASE("A double click that closes a dialog does not activate the row under it", "[tui][double-click]")
{
	const Sandbox sandbox;
	for (int i = 0; i < 24; ++i)
	{
		const QString folder = QStringLiteral("d%1").arg(i, 2, 10, QChar{ u'0' });
		REQUIRE(QDir{ sandbox.work({}) }.mkpath(folder));
		sandbox.createFile(QStringLiteral("work/%1/inside.txt").arg(folder));
	}
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("d00"));

	session->send(Keys::F7);
	requirePromptInput(*session, QStringLiteral("Name of the new folder"));
	const int cancelRow = rowWith(session->screen(), QStringLiteral("Cancel"));
	REQUIRE(cancelRow >= 0);
	const int cancelColumn = (int)session->screen().row(cancelRow).indexOf(QStringLiteral("Cancel"));
	REQUIRE(cancelColumn < panelWidth); // Over the focused left panel's rows

	const QString click = Mouse::leftClick(cancelColumn + 1, cancelRow);
	session->send(click + click);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Name of the new folder")); }, QStringLiteral("the dialog closed"));
	requireFolderNotEntered(*session, QStringLiteral("d00"));
}

TEST_CASE("A dashed line separates the columns in the header and the rows unless the GUI's setting turns it off", "[tui]")
{
	const bool separatorsShown = GENERATE(true, false);
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"));
	if (!separatorsShown)
	{
		QSettings settings{ sandbox.path(QStringLiteral("settings/GitHubSoft/File Commander.ini")), QSettings::IniFormat };
		settings.setValue(QStringLiteral("Interface/View/ShowColumnSeparators"), false);
	}
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));

	const auto headerText = [](const CTerminalScreen& screen) {
		const std::optional<int> row = columnHeaderRow(screen);
		return row ? panelPart(screen.row(*row), Side::Left) : QString{};
	};
	if (separatorsShown)
	{
		requireScreen(*session, [&](const CTerminalScreen& screen) {
			return headerText(screen).contains(QStringLiteral("┆Ext ↑")) && panelHasRowMatching(screen, QRegularExpression{ QStringLiteral("^a +┆txt +┆ +7(?:┆|$)") });
		}, QStringLiteral("a separator before each column after Name"));
	}
	else
	{
		requireScreen(*session, [&](const CTerminalScreen& screen) { return headerText(screen).contains(QStringLiteral("Ext ↑")); }, QStringLiteral("the Ext title"));
		CHECK_FALSE(session->screen().text().contains(u'┆'));
	}
}

TEST_CASE("View > Settings saves the settings shared with the GUI; the column lines follow at once", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));
	requireScreen(*session, [](const CTerminalScreen& screen) { return screen.text().contains(u'┆'); }, QStringLiteral("the column lines"));

	session->send(Keys::alt('v'));
	requireText(*session, QStringLiteral("Settings..."));
	session->send("i"sv);
	requireText(*session, QStringLiteral("[X] Show lines between columns"));
	session->send("l"sv);
	requireText(*session, QStringLiteral("[ ] Show lines between columns"));
	session->send("a"sv);
	requireText(*session, QStringLiteral("[ ] Ask for confirmation"));
	session->send(Keys::Enter);
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("Show lines between columns")) && !screen.text().contains(u'┆'); },
		QStringLiteral("the dialog closed and the column lines gone"));

	const QSettings settings{ sandbox.path(QStringLiteral("settings/GitHubSoft/File Commander.ini")), QSettings::IniFormat };
	CHECK_FALSE(settings.value(QStringLiteral("Interface/View/ShowColumnSeparators"), true).toBool());
	CHECK_FALSE(settings.value(QStringLiteral("Operations/CopyMove/AskForConfirmation"), true).toBool());
	CHECK(settings.value(QStringLiteral("Interface/Selection/RespectLastCursorPosition"), false).toBool());
}

TEST_CASE("A folder entered again starts on the item last under the cursor there unless the GUI's setting turns that off", "[tui]")
{
	const bool positionRestored = GENERATE(true, false);
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkdir(QStringLiteral("sub")));
	sandbox.createFile(QStringLiteral("work/sub/a.txt"));
	sandbox.createFile(QStringLiteral("work/sub/b.txt"));
	if (!positionRestored)
	{
		QSettings settings{ sandbox.path(QStringLiteral("settings/GitHubSoft/File Commander.ini")), QSettings::IniFormat };
		settings.setValue(QStringLiteral("Interface/Selection/RespectLastCursorPosition"), false);
	}
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work(QStringLiteral("sub")), QStringLiteral("b.txt"));
	moveCursorTo(*session, QStringLiteral("b.txt"));

	session->send(Keys::Backspace);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("sub")); }, QStringLiteral("the cursor on the folder left"));
	session->send(Keys::Enter);
	const QString expectedCursorItem = positionRestored ? QStringLiteral("b.txt") : QStringLiteral("..");
	requireScreen(*session, [&](const CTerminalScreen& screen) { return panelLists(screen, QStringLiteral("a.txt")) && cursorIsOn(screen, expectedCursorItem); },
		QStringLiteral("the folder entered again, with the cursor on %1").arg(expectedCursorItem));
}

TEST_CASE("Tabs wrap onto up to three rows; they scroll to the active tab or by the wheel and mark the rows hidden; a click on the second row activates its tab", "[tui]")
{
	const Sandbox sandbox;
	const QString longName = QStringLiteral("long-folder-name-") + QString(27, u'x'); // With its spaces, too wide to share a row with "work"
	REQUIRE(QDir{ sandbox.work({}) }.mkdir(longName));
	sandbox.createFile(QStringLiteral("work/marker.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("marker.txt"));

	const auto stripRow = [](const CTerminalScreen& screen, const int row) { return panelPart(screen.row(tabStripRow + row), Side::Left).trimmed(); };

	// Folders come first: the long one is right under ..
	session->send(Keys::Down);
	requireScreen(*session, [&](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(longName.left(20)); }, QStringLiteral("the cursor on the long folder"));
	session->send(Keys::ctrl(Keys::Up));
	requireScreen(*session, [&](const CTerminalScreen& screen) {
		return stripRow(screen, 0) == QStringLiteral("work") && stripRow(screen, 1) == longName && columnHeaderRow(screen) == tabStripRow + 2;
	}, QStringLiteral("the long folder's tab on the second row"));

	session->send(Mouse::leftClick(3, tabStripRow));
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelLists(screen, QStringLiteral("marker.txt")); }, QStringLiteral("the work tab active"));

	// New tabs come last: eight fill the third row, and a ninth starts a fourth, which scrolls the first out of view
	for (qsizetype tabs = 1; tabs <= 8; ++tabs)
	{
		session->send(Keys::ctrl('t'));
		requireScreen(*session, [&](const CTerminalScreen& screen) { return stripRow(screen, 2).count(QStringLiteral("work")) == tabs; },
			QStringLiteral("%1 tabs on the third row").arg(tabs));
	}
	CHECK(columnHeaderRow(session->screen()) == tabStripRow + maxTabStripRows);

	// The last column now holds the marks for hidden rows, so seven tabs fit a row
	const QString longTabRowBelowHiddenRow = longName + QStringLiteral("  ▲");
	session->send(Keys::ctrl('t'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return stripRow(screen, 0) == longTabRowBelowHiddenRow && stripRow(screen, 2) == QStringLiteral("work  work"); },
		QStringLiteral("the rows scrolled to the new tab, with a mark for the row above"));
	CHECK(columnHeaderRow(session->screen()) == tabStripRow + maxTabStripRows);

	session->send(Mouse::wheel(10, tabStripRow, true));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return stripRow(screen, 0) == QStringLiteral("work") && stripRow(screen, 2).endsWith(QStringLiteral("▼")); },
		QStringLiteral("the first rows, with a mark for the row below"));

	// Another active tab: the rows scroll to it again
	session->send(Keys::ctrl(Keys::PageUp));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return stripRow(screen, 0) == longTabRowBelowHiddenRow; }, QStringLiteral("the rows scrolled to the active tab"));

	// Next from the last tab is the first
	session->send(Keys::ctrl(Keys::PageDown));
	session->send(Keys::ctrl(Keys::PageDown));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return stripRow(screen, 0) == QStringLiteral("work") && stripRow(screen, 1) == longName; },
		QStringLiteral("the rows scrolled back to the first tab"));
}

TEST_CASE("fcterm shows the working folder or its folder argument in the tab already showing it or else in the active tab", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"));
	sandbox.createFile(QStringLiteral("other/b.txt"));
	const auto tabStrip = [](const CTerminalScreen& screen) { return panelPart(screen.row(tabStripRow), Side::Left).trimmed(); };
	// Starts fcterm in the work folder and waits for listedName on the left side
	const auto start = [&](const QStringList& folderArgument, const QString& listedName) {
		auto session = startFcterm(sandbox, { .workingFolder = sandbox.work({}), .extraArguments = folderArgument });
		requireScreen(*session, [&](const CTerminalScreen& screen) { return panelLists(screen, listedName); }, QStringLiteral("%1 listed").arg(listedName));
		return session;
	};
	const auto quit = [](CTerminalSession& session) {
		session.send(Keys::alt('x'));
		REQUIRE(session.waitForExit() == 0);
	};

	auto session = start({}, QStringLiteral("a.txt"));
	session->send(Keys::ctrl('t'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return tabStrip(screen) == QStringLiteral("work  work"); }, QStringLiteral("two work tabs"));
	quit(*session);

	session = start({ QStringLiteral("../other") }, QStringLiteral("b.txt"));
	CHECK(tabStrip(session->screen()) == QStringLiteral("work  other"));
	quit(*session);

	session = start({}, QStringLiteral("a.txt"));
	CHECK(tabStrip(session->screen()) == QStringLiteral("work  other"));
	quit(*session);
}

TEST_CASE("F3 shows the file in the viewer over the menu bar; its encoding and the viewer's keys are below it in 80 columns; Esc returns to the panel", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/viewed.txt"), "first line\nsecond line\n");
	auto session = startFcterm(sandbox, { .columns = 80 });
	const QString menuBar = session->screen().row(0);
	openInViewer(*session, sandbox, QStringLiteral("viewed.txt"));

	requireText(*session, QStringLiteral("second line"));
	CHECK(session->screen().row(0).contains(QStringLiteral("viewed.txt")));
	CHECK(session->screen().row(viewerFirstRow).mid(1).startsWith(QStringLiteral("first line")));
	requireViewerStatus(*session, QStringLiteral("Line 1 of 2  100%")); // The row's right end
	CHECK(session->screen().row(viewerStatusRow).contains(QStringLiteral("UTF-8 · Wrap")));
	CHECK(session->screen().row(hintRow).contains(QStringLiteral("1 Auto")));
	CHECK(session->screen().row(hintRow).contains(QStringLiteral("6 Hex")));
	CHECK(session->screen().row(hintRow).contains(QStringLiteral("7 Image")));
	CHECK(session->screen().row(keyRow).contains(QStringLiteral("Ctrl-F Find")));
	CHECK(session->screen().row(keyRow).contains(QStringLiteral("Esc Close")));

	session->send(Keys::Escape);
	requireText(*session, QStringLiteral("F2 Rename"));
	CHECK_FALSE(session->screen().contains(QStringLiteral("second line")));
	CHECK(session->screen().row(0) == menuBar);
	CHECK(cursorIsOn(session->screen(), QStringLiteral("viewed.txt")));
}

TEST_CASE("A path too long for a title is elided in the middle; in the panel and in the viewer", "[tui]")
{
	const Sandbox sandbox;
	// Too long for either title wherever the sandbox is
	const QString folder = QStringLiteral("work/") + QString(100, u'x') + QStringLiteral("/last-folder");
	REQUIRE(QDir{ sandbox.path({}) }.mkpath(folder));
	sandbox.createFile(folder + QStringLiteral("/viewed.txt"));
	auto session = startFcterm(sandbox, { .workingFolder = sandbox.path(folder) });
	const auto titleIsElided = [](const QString& title, const QString& name) { return title.contains(QStringLiteral("...")) && title.contains(name); };
	requireScreen(*session, [&](const CTerminalScreen& screen) { return titleIsElided(panelPart(screen.row(1), Side::Left), QStringLiteral("last-folder")); },
		QStringLiteral("the panel's title ending with last-folder"));

	moveCursorTo(*session, QStringLiteral("viewed.txt"));
	session->send(Keys::F3);
	requireScreen(*session, [&](const CTerminalScreen& screen) { return titleIsElided(screen.row(0), QStringLiteral("viewed.txt")); },
		QStringLiteral("the viewer's title ending with viewed.txt"));
}

TEST_CASE("An elided search result keeps emoji and accented letters whole", "[tui]")
{
	const Sandbox sandbox;
	const QString emoji = QStringLiteral("😀"), accentedLetter = QStringLiteral("я") + QChar{ 0x301 };
	for (const QString& character : { emoji, accentedLetter })
	{
		// The prefix lengths shift where the cuts land within the repeated characters
		for (const int dashCount : { 1, 2, 3, 4 })
			sandbox.createFile(QStringLiteral("work/long") + QString(dashCount, u'-') + character.repeated(60));
	}
	sandbox.createFile(QStringLiteral("work/hay.txt"));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("hay.txt"));
	findByName(*session, QStringLiteral("long-"), QStringLiteral("Search completed, 8 items found"));

	const QString screenText = session->screen().text();
	INFO(screenText);
	CHECK(screenText.contains(emoji + QStringLiteral("...")));
	CHECK(screenText.contains(QStringLiteral("...") + emoji));
	CHECK(screenText.contains(accentedLetter + QStringLiteral("...")));
	CHECK(screenText.contains(QStringLiteral("...") + accentedLetter));
	CHECK_FALSE(screenText.contains(QChar::ReplacementCharacter));
	CHECK_FALSE(screenText.contains(u'?'));
	CHECK_FALSE(screenText.contains(QStringLiteral("я...")));
	CHECK_FALSE(screenText.contains(QStringLiteral(".") + QChar{ 0x301 }));
}

TEST_CASE("The viewer wraps a long line after a space; Shift+W turns wrapping off and on; the next viewer keeps the choice", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/long.txt"), "start " + QByteArray(120, 'x') + " finale\n");
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("long.txt"));

	requireText(*session, QStringLiteral("x finale"));
	CHECK(rowWith(session->screen(), QStringLiteral("start")) < rowWith(session->screen(), QStringLiteral("xxx")));

	session->send(QStringLiteral("W"));
	requireViewerStatus(*session, QStringLiteral("No wrap"));
	CHECK_FALSE(session->screen().contains(QStringLiteral("finale")));
	CHECK(rowWith(session->screen(), QStringLiteral("start xxx")) >= 0);

	closeViewer(*session);
	session->send(Keys::F3);
	requireViewer(*session);
	requireViewerStatus(*session, QStringLiteral("No wrap"));

	session->send(QStringLiteral("W"));
	requireViewerStatus(*session, QStringLiteral("· Wrap"));
	requireText(*session, QStringLiteral("x finale"));
}

TEST_CASE("The viewer shows binary content as Latin-1; 6 shows its bytes in hex; 4 refuses it as UTF-8; 1 detects the encoding again", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/binary.bin"), QByteArray("AB\0C", 4));
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("binary.bin"));
	requireViewerStatus(*session, QStringLiteral("Latin-1"));

	session->send(QStringLiteral("6"));
	requireText(*session, QStringLiteral("00000000  41 42 00 43"));
	requireText(*session, QStringLiteral("│ AB.C"));
	requireViewerStatus(*session, QStringLiteral("Hex"));

	session->send(QStringLiteral("4"));
	requireViewerStatus(*session, QStringLiteral("The file is not text in this encoding"));
	CHECK(session->screen().row(viewerStatusRow).contains(QStringLiteral("Hex")));

	session->send(QStringLiteral("1"));
	requireViewerStatus(*session, QStringLiteral("Latin-1"));
}

TEST_CASE("The viewer reads a UTF-16 file by its byte order mark", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/wide.txt"), QByteArray("\xFF\xFEw\0i\0d\0e\0", 10));
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("wide.txt"));
	requireViewerStatus(*session, QStringLiteral("UTF-16LE"));
	CHECK(session->screen().row(viewerFirstRow).mid(1).startsWith(QStringLiteral("wide")));
}

// The viewer's rows holding a run of `width` half-block cells
[[nodiscard]] static int imageRowCount(const CTerminalScreen& screen, const int width)
{
	const QString cells(width, QChar{ u'▀' });
	int count = 0;
	for (int row = viewerFirstRow; row < viewerStatusRow; ++row)
		count += screen.row(row).contains(cells) ? 1 : 0;
	return count;
}

TEST_CASE("The viewer shows an image as half-block cells - two pixel rows a cell and never enlarged; 6 shows its bytes and 7 the image again; Find and Shift+W are not available for it", "[tui]")
{
	const Sandbox sandbox;
	createImage(sandbox, QStringLiteral("picture.png"), 20, 10);
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("picture.png"));
	requireViewerStatus(*session, QStringLiteral("PNG · 20×10"));
	CHECK(imageRowCount(session->screen(), 20) == 5);
	CHECK(imageRowCount(session->screen(), 21) == 0);

	session->send(QStringLiteral("6"));
	requireText(*session, QStringLiteral("00000000  89 50 4E 47"));
	requireViewerStatus(*session, QStringLiteral("Hex"));

	session->send(QStringLiteral("7"));
	requireViewerStatus(*session, QStringLiteral("PNG · 20×10"));
	CHECK(imageRowCount(session->screen(), 20) == 5);

	session->send(Keys::ctrl('f'));
	requireViewerStatus(*session, QStringLiteral("Not available for an image"));
	session->send(QStringLiteral("7"));
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.row(viewerStatusRow).contains(QStringLiteral("Not available")); }, QStringLiteral("the message cleared"));
	session->send(QStringLiteral("W"));
	requireViewerStatus(*session, QStringLiteral("Not available for an image"));
}

TEST_CASE("The viewer shrinks an image larger than itself to fit and keeps its shape", "[tui]")
{
	const Sandbox sandbox;
	createImage(sandbox, QStringLiteral("wide.png"), 392, 100);
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("wide.png"));
	requireViewerStatus(*session, QStringLiteral("PNG · 392×100"));
	// A quarter: the viewer is 98 cells wide; 25 pixel rows take 13 cells, the last one half
	CHECK(imageRowCount(session->screen(), 98) == 13);
}

TEST_CASE("The viewer draws edges finer than half a cell with eighth blocks", "[tui]")
{
	const Sandbox sandbox;
	QImage image{ 392, 100, QImage::Format_RGB32 }; // Shown at a quarter: 4 pixels to a cell's width
	image.fill(Qt::white);
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); x += 4)
			image.setPixel(x, y, qRgb(0, 0, 0));
	}
	REQUIRE(image.save(sandbox.work(QStringLiteral("stripes.png"))));

	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("stripes.png"));
	requireViewerStatus(*session, QStringLiteral("PNG · 392×100"));
	CHECK(session->screen().contains(QString(98, QChar{ u'▎' })));
}

TEST_CASE("The viewer shows a file that is not an image as text and 7 says so; a damaged image and an SVG show as text with the reason", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/notes.txt"), "plain text");
	sandbox.createFile(QStringLiteral("work/damaged.png"), QByteArray("\x89PNG\r\n\x1a\n", 8) + "not image data");
	sandbox.createFile(QStringLiteral("work/drawing.svg"), R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="8"></svg>)");
	auto session = startFcterm(sandbox);

	openInViewer(*session, sandbox, QStringLiteral("notes.txt"));
	requireViewerStatus(*session, QStringLiteral("UTF-8"));
	session->send(QStringLiteral("7"));
	requireViewerStatus(*session, QStringLiteral("The file is not an image"));
	CHECK(session->screen().contains(QStringLiteral("plain text")));
	closeViewer(*session);

	openInViewer(*session, sandbox, QStringLiteral("damaged.png"));
	requireViewerStatus(*session, QStringLiteral("Not shown as an image: "));
	closeViewer(*session);

	openInViewer(*session, sandbox, QStringLiteral("drawing.svg"));
	requireViewerStatus(*session, QStringLiteral("Not shown as an image: SVG images are not supported"));
	CHECK(session->screen().contains(QStringLiteral("<svg")));
}

TEST_CASE("The viewer goes by the extension - a text starting like a PBM image shows as text; 7 decodes any file; a PNG named .jpg shows as an image", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/priorities.txt"), "P1 priorities\nsecond line\n");
	createImage(sandbox, QStringLiteral("picture.png"), 20, 10);
	REQUIRE(QFile::copy(sandbox.work(QStringLiteral("picture.png")), sandbox.work(QStringLiteral("picture.bin"))));
	REQUIRE(QFile::copy(sandbox.work(QStringLiteral("picture.png")), sandbox.work(QStringLiteral("photo.jpg"))));
	auto session = startFcterm(sandbox);

	openInViewer(*session, sandbox, QStringLiteral("priorities.txt"));
	requireViewerStatus(*session, QStringLiteral("UTF-8"));
	CHECK_FALSE(session->screen().row(viewerStatusRow).contains(QStringLiteral("Not shown as an image")));
	session->send(QStringLiteral("7"));
	requireViewerStatus(*session, QStringLiteral("Unable to read image data"));
	CHECK(session->screen().contains(QStringLiteral("second line")));
	closeViewer(*session);

	openInViewer(*session, sandbox, QStringLiteral("picture.bin"));
	requireViewerStatus(*session, QStringLiteral("Latin-1"));
	session->send(QStringLiteral("7"));
	requireViewerStatus(*session, QStringLiteral("PNG · 20×10"));
	CHECK(imageRowCount(session->screen(), 20) == 5);
	closeViewer(*session);

	openInViewer(*session, sandbox, QStringLiteral("photo.jpg"));
	requireViewerStatus(*session, QStringLiteral("PNG · 20×10"));
}

TEST_CASE("In the viewer - Ctrl+F finds text below the screen; F3 the next match and Shift+F3 the previous one; restarting from the other end", "[tui]")
{
	const Sandbox sandbox;
	QByteArray lines;
	for (int line = 1; line <= 100; ++line)
		lines += "line " + QByteArray::number(line) + (line == 50 || line == 70 ? " needle" : "") + '\n';
	sandbox.createFile(QStringLiteral("work/lines.txt"), lines);
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("lines.txt"));

	findInViewer(*session, QStringLiteral("needle"));
	requireViewerStatus(*session, QStringLiteral("Found at line 50"));
	requireText(*session, QStringLiteral("line 50 needle"));

	session->send(Keys::F3);
	requireViewerStatus(*session, QStringLiteral("Found at line 70"));
	session->send(Keys::F3);
	requireViewerStatus(*session, QStringLiteral("Search restarted from the top: found at line 50"));
	session->send(Keys::shift(Keys::F3));
	requireViewerStatus(*session, QStringLiteral("Search restarted from the bottom: found at line 70"));
	requireText(*session, QStringLiteral("line 70 needle"));

	findInViewer(*session, QStringLiteral("absent"));
	requireViewerStatus(*session, QStringLiteral("Not found"));
}

TEST_CASE("In the viewer - a text with an emoji is found in a long file whatever its case; F3 finds the next one", "[tui]")
{
	const Sandbox sandbox;
	QByteArray lines;
	for (int line = 1; line <= 100; ++line)
		lines += "line " + QByteArray::number(line) + (line == 50 || line == 70 ? " 😀 needle" : "") + '\n';
	sandbox.createFile(QStringLiteral("work/lines.txt"), lines);
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("lines.txt"));

	findInViewer(*session, QStringLiteral("😀 NEEDLE"));
	requireViewerStatus(*session, QStringLiteral("Found at line 50"));
	session->send(Keys::F3);
	requireViewerStatus(*session, QStringLiteral("Found at line 70"));
	session->send(Keys::shift(Keys::F3));
	requireViewerStatus(*session, QStringLiteral("Found at line 50"));
}

TEST_CASE("In the viewer - Find tells a regex too complex for the text from one not found", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/complex.txt"), QByteArray(40, 'a') + "! b");
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("complex.txt"));

	findInViewer(*session, QStringLiteral("(a+)+$|b"), true);
	requireViewerStatus(*session, QStringLiteral("Nothing found: the regex may be too complex"));
	findInViewer(*session, QStringLiteral("c+"));
	requireViewerStatus(*session, QStringLiteral("Not found"));
}

TEST_CASE("Ctrl+Q shows the file under the cursor over the other panel; follows the cursor but not onto a folder; leaves the focus where it was; Ctrl+Q ends it", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("sub")));
	sandbox.createFile(QStringLiteral("work/a.txt"), "the first contents");
	sandbox.createFile(QStringLiteral("work/b.txt"), "the second contents");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));
	moveCursorTo(*session, QStringLiteral("a.txt"));

	static constexpr int quickViewFirstRow = 2; // Under the panel's top edge
	const auto quickViewShows = [](const CTerminalScreen& screen, const QString& text) {
		return panelPart(screen.row(quickViewFirstRow), Side::Right).startsWith(text);
	};
	session->send(Keys::ctrl('q'));
	requireScreen(*session, [&](const CTerminalScreen& screen) { return quickViewShows(screen, QStringLiteral("the first contents")); }, QStringLiteral("a.txt in quick view"));
	CHECK(panelPart(session->screen().row(1), Side::Right).contains(QStringLiteral("a.txt")));
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen, Side::Right).contains(QStringLiteral("UTF-8 · Wrap")); },
		QStringLiteral("quick view's status row"));

	session->send(Keys::Down);
	requireScreen(*session, [&](const CTerminalScreen& screen) { return quickViewShows(screen, QStringLiteral("the second contents")); }, QStringLiteral("b.txt in quick view"));

	session->send(Keys::Home);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("..")); }, QStringLiteral("the cursor on .."));
	CHECK(quickViewShows(session->screen(), QStringLiteral("the second contents")));

	// Tab has no other panel to go to: the left panel's cursor still moves
	session->send(Keys::Tab);
	session->send(Keys::Down);
	requireScreen(*session, [](const CTerminalScreen& screen) { return cursorIsOn(screen, QStringLiteral("sub")); }, QStringLiteral("the cursor on sub in the left panel"));

	session->send(Keys::ctrl('q'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelPart(screen.row(2), Side::Right).trimmed().startsWith(QStringLiteral("Name")); },
		QStringLiteral("the right panel's column header again"));
	CHECK_FALSE(session->screen().contains(QStringLiteral("the second contents")));
}

TEST_CASE("Quick view reads at most 20 MiB of a file; it says so", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/large.txt"), QByteArray(20 * 1024 * 1024 + 1, 'x'));
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("large.txt"));
	moveCursorTo(*session, QStringLiteral("large.txt"));

	session->send(Keys::ctrl('q'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen, Side::Right).contains(QStringLiteral("First 20 MiB")); },
		QStringLiteral("the note in quick view's status row"));
}

TEST_CASE("Quick view shows an image; the next image when the cursor moves", "[tui]")
{
	const Sandbox sandbox;
	createImage(sandbox, QStringLiteral("picture.png"), 20, 10);
	createImage(sandbox, QStringLiteral("second.png"), 30, 10);
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("picture.png"));
	moveCursorTo(*session, QStringLiteral("picture.png"));

	session->send(Keys::ctrl('q'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen, Side::Right).contains(QStringLiteral("PNG · 20×10")); },
		QStringLiteral("the image's format and size in quick view's status row"));
	CHECK(session->screen().contains(QString(20, QChar{ u'▀' })));
	CHECK_FALSE(session->screen().contains(QString(21, QChar{ u'▀' })));

	session->send(Keys::Down);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen, Side::Right).contains(QStringLiteral("PNG · 30×10")); },
		QStringLiteral("the second image's format and size in quick view's status row"));
	requireText(*session, QString(30, QChar{ u'▀' }));
}

TEST_CASE("Quick view shows the last of the files that the cursor quickly moves over", "[tui]")
{
	const Sandbox sandbox;
	for (int i = 1; i <= 5; ++i)
		createImage(sandbox, QStringLiteral("image%1.png").arg(i), 1000 + i, 1000);
	sandbox.createFile(QStringLiteral("work/notes.txt"), "plain text");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("image1.png"));
	moveCursorTo(*session, QStringLiteral("image1.png"));
	session->send(Keys::ctrl('q'));
	for (int i = 2; i <= 5; ++i)
		session->send(Keys::Down);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen, Side::Right).contains(QStringLiteral("PNG · 1005×1000")); }, QStringLiteral("the last image"));

	// Over an image to a text
	session->send(Keys::Up);
	session->send(Keys::Down);
	session->send(Keys::Down);
	const auto textShown = [](const CTerminalScreen& screen) { return panelPart(screen.row(2), Side::Right).startsWith(QStringLiteral("plain text")); };
	requireScreen(*session, textShown, QStringLiteral("the text"));
	// Nothing on the screen tells when an image that is no longer wanted has been read
	CHECK_FALSE(session->waitFor([&](const CTerminalScreen& screen) { return !textShown(screen); }, 500ms));
}

TEST_CASE("The viewer keeps showing an image whose file has gone; 6 says why there are no bytes", "[tui]")
{
	const Sandbox sandbox;
	createImage(sandbox, QStringLiteral("picture.png"), 20, 10);
	auto session = startFcterm(sandbox);
	openInViewer(*session, sandbox, QStringLiteral("picture.png"));
	requireViewerStatus(*session, QStringLiteral("PNG · 20×10"));

	REQUIRE(QFile::remove(sandbox.work(QStringLiteral("picture.png"))));
	session->send(QStringLiteral("6"));
	requireViewerStatus(*session, QStringLiteral("Cannot read the file"));
	CHECK(imageRowCount(session->screen(), 20) == 5);
}

TEST_CASE("The viewer stays with the bytes chosen while it reads the image; 7 shows the image", "[tui]")
{
	const Sandbox sandbox;
	createImage(sandbox, QStringLiteral("large.png"), 4000, 3000);
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("large.png"));
	moveCursorTo(*session, QStringLiteral("large.png"));
	session->send(Keys::F3);
	session->send(QStringLiteral("6"));
	requireText(*session, QStringLiteral("00000000  89 50 4E 47"));
	// Nothing on the screen tells when the image has been read
	CHECK_FALSE(session->waitFor([](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("00000000  89 50 4E 47")); }, 1s));

	session->send(QStringLiteral("7"));
	requireViewerStatus(*session, QStringLiteral("PNG · 4000×3000"));
	CHECK(imageRowCount(session->screen(), 67) == 25);
}

#ifndef _WIN32
// Waits for the image and checks that it covers these cells
static void requireSixelImage(CTerminalSession& session, const size_t imageIndex, const QRect& cells)
{
	requireScreen(session, [imageIndex](const CTerminalScreen& screen) { return screen.sixelImages().size() > imageIndex; }, QStringLiteral("Sixel image %1").arg(imageIndex + 1));
	const CTerminalScreen::SixelImage& image = session.screen().sixelImages()[imageIndex];
	CHECK(QPoint{ image.column, image.row } == cells.topLeft());
	CHECK(image.data.contains(QStringLiteral("\"1;1;%1;%2#").arg(cells.width() * CTerminalScreen::sixelCellWidth).arg(cells.height() * CTerminalScreen::sixelCellHeight)));
	CHECK_FALSE(session.screen().contains(u"▀"));
}

// A 392x100 image in the viewer, and a square one in quick view
constexpr QRect wideInViewer{ 1, 7, 98, 13 }, squareInViewer{ 25, 1, 50, 25 }, squareInQuickView{ panelWidth + 1, 2, 48, 24 };

TEST_CASE("On a terminal with Sixel the viewer draws a shrunk image in Sixel; again after the bytes covered it", "[tui]")
{
	const Sandbox sandbox;
	createImage(sandbox, QStringLiteral("wide.png"), 392, 100);
	auto session = startFcterm(sandbox, { .sixel = true });
	openInViewer(*session, sandbox, QStringLiteral("wide.png"));
	requireSixelImage(*session, 0, wideInViewer);

	session->send(QStringLiteral("6"));
	requireText(*session, QStringLiteral("00000000  89 50 4E 47"));
	session->send(QStringLiteral("7"));
	requireSixelImage(*session, 1, wideInViewer);
}

TEST_CASE("On a terminal with Sixel quick view draws the image again once a menu or the viewer no longer covers it", "[tui]")
{
	const Sandbox sandbox;
	createImage(sandbox, QStringLiteral("square.png"), 400, 400);
	auto session = startFcterm(sandbox, { .sixel = true });
	goTo(*session, sandbox.work({}), QStringLiteral("square.png"));
	moveCursorTo(*session, QStringLiteral("square.png"));
	session->send(Keys::ctrl('q'));
	requireSixelImage(*session, 0, squareInQuickView);

	session->send(Keys::alt('o')); // Tools, the last menu: it reaches over the right side
	requireText(*session, QStringLiteral("Compare files by contents"));
	CHECK(session->screen().sixelImages().size() == 1);
	session->send(Keys::Escape);
	requireSixelImage(*session, 1, squareInQuickView);

	session->send(Keys::F3);
	requireSixelImage(*session, 2, squareInViewer);
	closeViewer(*session);
	requireSixelImage(*session, 3, squareInQuickView);
}

TEST_CASE("On a terminal with Sixel an image that is not shrunk is drawn in glyphs", "[tui]")
{
	const Sandbox sandbox;
	createImage(sandbox, QStringLiteral("a_small.png"), 20, 10);
	createImage(sandbox, QStringLiteral("b_wide.png"), 392, 100);
	auto session = startFcterm(sandbox, { .sixel = true });
	openInViewer(*session, sandbox, QStringLiteral("a_small.png"));
	requireViewerStatus(*session, QStringLiteral("PNG · 20×10"));
	CHECK(imageRowCount(session->screen(), 20) == 5);
	// Nothing on the screen tells that no Sixel image follows
	CHECK_FALSE(session->waitFor([](const CTerminalScreen& screen) { return !screen.sixelImages().empty(); }, 500ms));
	closeViewer(*session);

	openInViewer(*session, sandbox, QStringLiteral("b_wide.png"));
	requireSixelImage(*session, 0, wideInViewer);
}
#endif

TEST_CASE("F4 opens the editor on the file in its folder", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/edited.txt"));
	requireRecordedLaunch(recordedLaunch(sandbox, "EDITOR", QStringLiteral("edited.txt"), Keys::F4), sandbox.work(QStringLiteral("edited.txt")));
}

#ifdef _WIN32
TEST_CASE("F4 starts an editor named without its extension; a .com file in PATH included", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/edited.txt"));
	REQUIRE(QDir{}.mkpath(sandbox.path(QStringLiteral("bin"))));
	REQUIRE(QFile::copy(QCoreApplication::applicationFilePath(), sandbox.path(QStringLiteral("bin/recorder.com"))));

	// The copy loads its DLLs from the test executable's folder, through PATH
	const QString path = QDir::toNativeSeparators(sandbox.path(QStringLiteral("bin"))) + u';' + QDir::toNativeSeparators(QCoreApplication::applicationDirPath()) + u';'
		+ qEnvironmentVariable("PATH");
	const QStringList record = recordedLaunch(sandbox, "EDITOR", QStringLiteral("edited.txt"), Keys::F4, { { QStringLiteral("PATH"), path } }, QStringLiteral("recorder"));
	requireRecordedLaunch(record, sandbox.work(QStringLiteral("edited.txt")));
}
#endif

TEST_CASE("F4 with a missing editor says why it failed", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/edited.txt"));
	auto session = startFcterm(sandbox, { .variables = { { QStringLiteral("EDITOR"), QStringLiteral("no-such-editor-for-tui-test") } } });
	goTo(*session, sandbox.work({}), QStringLiteral("edited.txt"));
	moveCursorTo(*session, QStringLiteral("edited.txt"));

	session->send(Keys::F4);
	requireText(*session, QStringLiteral("no-such-editor-for-tui-test did not start"));
}

TEST_CASE("Enter runs a program and keeps its output until Enter", "[tui]")
{
	const Sandbox sandbox;
#ifdef _WIN32
	const QString program = QStringLiteral("program.bat");
	sandbox.createFile(QStringLiteral("work/") + program, "@echo output of the program\r\n");
#else
	const QString program = QStringLiteral("program.sh");
	sandbox.createScript(QStringLiteral("work/") + program, "#!/bin/sh\necho output of the program\n");
#endif
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), program);
	moveCursorTo(*session, program);

	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("Press Enter to return to File Commander"));
	CHECK(session->screen().contains(QStringLiteral("output of the program")));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("F2 Rename"));
}

TEST_CASE("Ctrl+O runs the shell in the panel's folder until it exits", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"));
#ifdef _WIN32
	// The shell is COMSPEC, cmd.exe
	auto session = startFcterm(sandbox, { .variables = { { QStringLiteral("PROMPT"), QStringLiteral("shell-ready$G") } } });
	const QString printFolder = QStringLiteral("cd > folder.txt");
#else
	auto session = startFcterm(sandbox, { .variables = { { QStringLiteral("SHELL"), QStringLiteral("/bin/sh") }, { QStringLiteral("PS1"), QStringLiteral("shell-ready>") } } });
	const QString printFolder = QStringLiteral("pwd > folder.txt");
#endif
	goTo(*session, sandbox.work({}), QStringLiteral("a.txt"));

	session->send(Keys::ctrl('o'));
	requireText(*session, QStringLiteral("shell-ready>"));
	session->send(printFolder); // Not typeText(): its End would reach the shell as input
	session->send(Keys::Enter);
	const QString folderFile = sandbox.work(QStringLiteral("folder.txt"));
	requireScreen(*session, [&](const CTerminalScreen&) { return QFileInfo{ folderFile }.size() > 0; }, QStringLiteral("the shell's folder written"));
	session->send(QStringLiteral("exit"));
	session->send(Keys::Enter);
	// fcterm redraws the whole screen when it takes the terminal back
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.contains(QStringLiteral("shell-ready>")) && screen.contains(QStringLiteral("F2 Rename")); },
		QStringLiteral("fcterm back"));

	QFile folder{ folderFile };
	REQUIRE(folder.open(QFile::ReadOnly));
	CHECK(canonical(QString::fromLocal8Bit(folder.readAll()).trimmed()) == canonical(sandbox.work({})));
}

#ifndef _WIN32
TEST_CASE("Ctrl+C stops the running program but not fcterm", "[tui]")
{
	const Sandbox sandbox;
	// Not "echo; sleep": an interrupt that reaches the shell before it starts sleep leaves sleep running
	sandbox.createScript(QStringLiteral("work/slow.sh"), "#!/bin/sh\nexec " + quoted(testExecutable()).toUtf8() + " --print-then-sleep started\n");
	auto session = startFcterm(sandbox);
	goTo(*session, sandbox.work({}), QStringLiteral("slow.sh"));
	moveCursorTo(*session, QStringLiteral("slow.sh"));

	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("started"));
	session->send(Keys::ctrl('c'));
	requireText(*session, QStringLiteral("Press Enter to return to File Commander"));
	CHECK_FALSE(session->screen().contains(QStringLiteral("finished")));
	session->send(Keys::Enter);
	requireText(*session, QStringLiteral("F2 Rename"));
}

TEST_CASE("Enter on a document without a desktop shows it in the viewer", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/document.md"), "# The document's title");
	std::map<QString, QString> noDesktop; // Linux: no display, which startFcterm already ensures
#ifdef __APPLE__
	// macOS: a remote session
	noDesktop[QStringLiteral("SSH_CONNECTION")] = QStringLiteral("192.0.2.1 50000 192.0.2.2 22");
#endif
	auto session = startFcterm(sandbox, { .variables = noDesktop });
	goTo(*session, sandbox.work({}), QStringLiteral("document.md"));
	moveCursorTo(*session, QStringLiteral("document.md"));
	session->send(Keys::Enter);
	requireViewer(*session);
	requireText(*session, QStringLiteral("# The document's title"));
}

TEST_CASE("Alt+C over SSH copies the paths through the terminal", "[tui]")
{
	const Sandbox sandbox;
	sandbox.createFile(QStringLiteral("work/a.txt"));
	sandbox.createFile(QStringLiteral("work/with space.txt"));
	auto session = startFcterm(sandbox, { .variables = { { QStringLiteral("SSH_CONNECTION"), QStringLiteral("192.0.2.1 50000 192.0.2.2 22") } } });
	goTo(*session, sandbox.work({}), QStringLiteral("with space.txt"));
	moveCursorTo(*session, QStringLiteral("a.txt"));

	// One shell word per line: a path that needs quoting is in single quotes
	const auto clipboardPaths = [&session] {
		QStringList paths;
		for (const QString& line : session->screen().clipboardText().split(u'\n'))
			paths.push_back(canonical(line.startsWith(u'\'') && line.endsWith(u'\'') ? line.mid(1, line.size() - 2) : line));
		return paths;
	};

	session->send(Keys::alt('c'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.clipboardText().isEmpty(); }, QStringLiteral("the current item's path in the clipboard"));
	CHECK(clipboardPaths() == QStringList{ canonical(sandbox.work(QStringLiteral("a.txt"))) });

	session->send(Keys::Insert);
	session->send(Keys::Insert);
	requireScreen(*session, [](const CTerminalScreen& screen) { return panelStatus(screen).startsWith(QStringLiteral("2 files, 0 folders selected")); },
		QStringLiteral("both files selected"));
	session->send(Keys::alt('c'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return screen.clipboardText().contains(u'\n'); }, QStringLiteral("both paths in the clipboard"));
	CHECK(session->screen().clipboardText().endsWith(u'\''));
	CHECK(clipboardPaths() == QStringList{ canonical(sandbox.work(QStringLiteral("a.txt"))), canonical(sandbox.work(QStringLiteral("with space.txt"))) });
}

TEST_CASE("Alt+C over SSH copies the search result's path through the terminal", "[tui]")
{
	const Sandbox sandbox;
	REQUIRE(QDir{ sandbox.work({}) }.mkpath(QStringLiteral("sub")));
	sandbox.createFile(QStringLiteral("work/sub/with space.txt"));
	auto session = startFcterm(sandbox, { .variables = { { QStringLiteral("SSH_CONNECTION"), QStringLiteral("192.0.2.1 50000 192.0.2.2 22") } } });
	goTo(*session, sandbox.work({}), QStringLiteral("sub"));

	findByName(*session, QStringLiteral("space"), QStringLiteral("Search completed, 1 item found"));
	session->send(Keys::alt('c'));
	requireScreen(*session, [](const CTerminalScreen& screen) { return !screen.clipboardText().isEmpty(); }, QStringLiteral("the result's path in the clipboard"));
	const QString copied = session->screen().clipboardText();
	REQUIRE((copied.startsWith(u'\'') && copied.endsWith(u'\'')));
	CHECK(canonical(copied.mid(1, copied.size() - 2)) == canonical(sandbox.work(QStringLiteral("sub/with space.txt"))));
}
#endif
