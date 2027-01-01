#include "ctextviewer.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "widgets/clightningfastviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QKeySequence>
#include <QLabel>
#include <QList>
#include <QScrollBar>
#include <QString>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <QTextCodec>
#include <QThread>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <system_error>

namespace {

constexpr qsizetype loadLimit = 25'000'000;

// Repeats the lines until they are too large to load
QByteArray largeContent(const QByteArray& lines)
{
	return lines.repeated(loadLimit / lines.size() + 1);
}

struct ViewerHost
{
	ViewerHost()
	{
		REQUIRE(dir.isValid());
		viewer.setAttribute(Qt::WA_DontShowOnScreen);
		viewer.resize(700, 400);
		viewer.show();
	}

	[[nodiscard]] QString pathOf(const QString& name) const { return dir.filePath(name); }

	void write(const QString& name, const QByteArray& content, QIODevice::OpenMode mode = QIODevice::WriteOnly) const
	{
		QFile file{ pathOf(name) };
		REQUIRE(file.open(mode));
		REQUIRE(file.write(content) == content.size());
	}

	void open(const QString& name, const QByteArray& content)
	{
		write(name, content);
		REQUIRE(viewer.loadFile(pathOf(name)));
		QApplication::processEvents(); // A layout shows a new view, and gives it its size, only then
	}

	// A virus scanner can hold a new file for a moment
	[[nodiscard]] bool renameFolder(const QString& from, const QString& to) const
	{
		for (int attempt = 0; attempt < 50; ++attempt)
		{
			if (QDir{ dir.path() }.rename(from, to))
				return true;
			QThread::msleep(100);
		}
		return false;
	}

	// Null unless the fast viewer shows the content
	[[nodiscard]] CLightningFastViewerWidget* fastViewer() const
	{
		for (QWidget* const child : viewer.findChildren<QWidget*>())
		{
			if (auto* const found = dynamic_cast<CLightningFastViewerWidget*>(child))
				return found;
		}
		return nullptr;
	}

	// The content at the position in the view
	[[nodiscard]] QString textAt(int64_t position, int64_t size) const { return fastViewer()->describeMatch({ position, size }, 0).excerpt; }

	[[nodiscard]] QAction& action(const QString& shortcut) const
	{
		const QList<QAction*> actions = viewer.actions();
		const auto found = std::ranges::find_if(actions, [&](const QAction* candidate) { return candidate->shortcut() == QKeySequence{ shortcut }; });
		REQUIRE(found != actions.end());
		return **found;
	}
	void press(const QString& shortcut) const { action(shortcut).trigger(); }

	[[nodiscard]] bool showsLabel(const QString& textStart) const
	{
		return std::ranges::any_of(viewer.findChildren<QLabel*>(), [&](const QLabel* label) { return label->isVisible() && label->text().startsWith(textStart, Qt::CaseInsensitive); });
	}

	const QTemporaryDir dir;
	CTextViewer viewer;
};

QByteArray encoded(const QString& text, QStringConverter::Encoding encoding)
{
	QStringEncoder encoder{ encoding, QStringConverter::Flag::Default };
	return encoder.encode(text);
}

const QString russianLine = QStringLiteral("Все счастливые семьи похожи друг на друга, каждая несчастливая семья несчастлива по-своему.\n");

} // namespace

TEST_CASE("A file too large to load opens in the encoding that samples of it show", "[textviewer]")
{
	ViewerHost host;
	host.open(QStringLiteral("large.txt"), largeContent(QTextCodec::codecForName("Windows-1251")->fromUnicode(russianLine)));
	REQUIRE(host.fastViewer());
	CHECK(host.fastViewer()->searchesInBackground()); // As it does in content that it reads from disk
	CHECK(host.textAt(0, 15) == russianLine.left(15));
	CHECK(host.showsLabel(QStringLiteral("Text encoding: windows-1251, language: Russian")));
	CHECK(!host.showsLabel(QStringLiteral("Encoding detection skipped")));
	CHECK(!host.action(QStringLiteral("7")).isEnabled());
	CHECK(!host.action(QStringLiteral("8")).isEnabled());

	host.open(QStringLiteral("small.txt"), "text");
	CHECK(!host.fastViewer());
	CHECK(host.action(QStringLiteral("7")).isEnabled());
	CHECK(host.action(QStringLiteral("8")).isEnabled());
}

TEST_CASE("The View menu picks the encoding of a file too large to load", "[textviewer]")
{
	ViewerHost host;
	const auto byteOrder = GENERATE(QStringConverter::Utf16LE, QStringConverter::Utf16BE);
	const bool withByteOrderMark = GENERATE(false, true);
	const QByteArray mark = withByteOrderMark ? encoded(QString{ QChar{ QChar::ByteOrderMark } }, byteOrder) : QByteArray{};
	host.open(QStringLiteral("large.txt"), mark + largeContent(encoded(QStringLiteral("line of text\n"), byteOrder)));
	CHECK(host.textAt(0, 24) == QStringLiteral("line of text"));
	CHECK(host.action(QStringLiteral("5")).isChecked());

	host.press(QStringLiteral("2"));
	CHECK(host.textAt(mark.size(), 2) == QString::fromLatin1(encoded(QStringLiteral("l"), byteOrder)));
	CHECK(host.action(QStringLiteral("2")).isChecked());
	host.press(QStringLiteral("4"));
	CHECK(host.action(QStringLiteral("4")).isChecked());
	host.press(QStringLiteral("3"));
	CHECK(host.action(QStringLiteral("3")).isChecked());

	const QString key = GENERATE(QStringLiteral("1"), QStringLiteral("5"));
	host.press(key);
	CHECK(host.textAt(0, 24) == QStringLiteral("line of text"));
	CHECK(host.action(QStringLiteral("5")).isChecked());
}

TEST_CASE("Another encoding keeps the place in a file too large to load", "[textviewer]")
{
	const auto seed = std::random_device{}();
	CAPTURE(seed);
	std::mt19937 random{ seed };

	ViewerHost host;
	const QByteArray mark = GENERATE(QByteArray{}, QByteArray{ "\xEF\xBB\xBF" });
	host.open(QStringLiteral("large.txt"), mark + largeContent((russianLine + QStringLiteral("short\n")).toUtf8()));
	QScrollBar& scrollBar = *host.fastViewer()->verticalScrollBar();
	REQUIRE(scrollBar.maximum() > 0);
	scrollBar.setValue(GENERATE_REF(0, scrollBar.maximum() / 3, scrollBar.maximum()));
	const int64_t position = mark.size() + host.fastViewer()->topPosition();

	for (int i = 0; i < 20; ++i)
	{
		const int key = 1 + static_cast<int>(random() % 6);
		CAPTURE(i, key);
		host.press(QString::number(key));
		CHECK(std::abs(host.fastViewer()->topPosition() - position) < 20'000); // About a view, as much as the end of the file can take
	}
	host.press(QStringLiteral("4"));
	CHECK(mark.size() + host.fastViewer()->topPosition() == position);

	// From where the view was scrolled to in the other encoding
	host.press(QStringLiteral("2"));
	scrollBar.setValue(scrollBar.maximum() / 2);
	const int64_t scrolledTo = host.fastViewer()->topPosition();
	host.press(QStringLiteral("4"));
	CHECK(std::abs(host.fastViewer()->topPosition() - scrolledTo) < 300);
}

TEST_CASE("A binary file too large to load opens as Latin-1", "[textviewer]")
{
	ViewerHost host;
	host.open(QStringLiteral("large.bin"), largeContent(QByteArray{ "\x7F" "ELF\x02\x01\x00\xFF\x03", 9 }));
	CHECK(host.textAt(0, 4) == QStringLiteral("\x7F" "ELF"));
	CHECK(host.action(QStringLiteral("2")).isChecked());
	CHECK(host.showsLabel(QStringLiteral("Encoding detection skipped")));

	host.press(QStringLiteral("1"));
	CHECK(!host.showsLabel(QStringLiteral("Encoding detection skipped")));
}

TEST_CASE("A file too large to load is released on request and can be shown again", "[textviewer]")
{
	ViewerHost host;
	REQUIRE(QDir{ host.dir.path() }.mkdir(QStringLiteral("folder")));
	host.open(QStringLiteral("folder/large.txt"), largeContent("text\n"));

	host.viewer.closeFile();
	CHECK(host.showsLabel(QStringLiteral("The file was closed")));
	// Windows refuses to rename the folder of an open file
	REQUIRE(host.renameFolder(QStringLiteral("folder"), QStringLiteral("renamed")));
	host.press(QStringLiteral("4"));
	CHECK(host.showsLabel(QStringLiteral("Failed to load the file")));

	REQUIRE(host.renameFolder(QStringLiteral("renamed"), QStringLiteral("folder")));
	host.press(QStringLiteral("4"));
	CHECK(!host.showsLabel(QStringLiteral("Failed to load the file")));
	CHECK(host.textAt(0, 4) == QStringLiteral("text"));

	// Another file takes its place
	host.open(QStringLiteral("small.txt"), "text");
	CHECK(host.renameFolder(QStringLiteral("folder"), QStringLiteral("renamed")));
}

TEST_CASE("A file too large to load is not loaded through a symbolic link either", "[textviewer]")
{
	ViewerHost host;
	host.write(QStringLiteral("large.txt"), largeContent("text\n"));
	std::error_code error;
	std::filesystem::create_symlink(QFile{ host.pathOf(QStringLiteral("large.txt")) }.filesystemFileName(), QFile{ host.pathOf(QStringLiteral("link.txt")) }.filesystemFileName(), error);
	if (error)
	{
		WARN("Not tested: Windows lets only administrators create a symbolic link, unless in developer mode");
		return;
	}

	REQUIRE(host.viewer.loadFile(host.pathOf(QStringLiteral("link.txt"))));
	REQUIRE(host.fastViewer());
	CHECK(host.fastViewer()->searchesInBackground());
	CHECK(!host.action(QStringLiteral("7")).isEnabled());
}

TEST_CASE("A file that has grown too large to load is not loaded to render it", "[textviewer]")
{
	ViewerHost host;
	host.open(QStringLiteral("page.html"), "<b>text</b>");
	host.press(QStringLiteral("4"));
	host.write(QStringLiteral("page.html"), largeContent("text\n"), QIODevice::Append);

	host.press(QStringLiteral("7"));
	CHECK(!host.action(QStringLiteral("7")).isEnabled());
	CHECK(host.action(QStringLiteral("4")).isChecked());

	host.press(QStringLiteral("4"));
	REQUIRE(host.fastViewer());
	CHECK(host.fastViewer()->searchesInBackground());
}
