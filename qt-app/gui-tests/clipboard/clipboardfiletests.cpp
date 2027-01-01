#include "panel/fileclipboard.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "qtcore_helpers/qstring_helpers.hpp"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QDir>
#include <QFile>
#include <QImage>
#include <QMimeData>
#include <QTemporaryDir>
#include <QUrl>
RESTORE_COMPILER_WARNINGS

#include <vector>

using enum ClipboardFileFormat;

namespace
{

constexpr bool ctrlV = false, ctrlShiftV = true;

QImage testImage()
{
	QImage image{ 4, 3, QImage::Format_RGB32 };
	image.fill(Qt::darkCyan);
	return image;
}

// The folder path in the form a paste passes it: native separators, ending in one
QString folderPathOf(const QTemporaryDir& dir)
{
	return QDir::toNativeSeparators(dir.path() + '/');
}

QByteArray fileContents(const QString& path)
{
	QFile file{ path };
	REQUIRE(file.open(QIODevice::ReadOnly));
	return file.readAll();
}

QByteArray savedFileContents(const QMimeData& mimeData, ClipboardFileFormat format, const QString& fileName)
{
	QTemporaryDir dir;
	REQUIRE(dir.isValid());
	REQUIRE_FALSE(saveClipboardAsNewFile(mimeData, format, folderPathOf(dir)).has_value());
	return fileContents(dir.filePath(fileName));
}

// A selection copied from Chromium, as QMimeData::html() returns it on Windows
const QString renderedMarkdownHtml = QSL(
	"<html>\n<body>\n<!--StartFragment-->"
	"<h3 dir=\"ltr\" aria-level=\"4\">How the two relate</h3>"
	"<p dir=\"ltr\">Write <code dir=\"ltr\">r = (signal + 0.1) / (base + 0.1)</code>. Then:</p>"
	"<ul dir=\"ltr\"><li>current: <code dir=\"ltr\">d1 = r − 1</code></li><li><strong>R1. Symmetric weights.</strong> Today</li></ul>"
	"<div dir=\"ltr\"><div><table><thead><tr><th scope=\"col\">Signal vs base</th><th scope=\"col\"><code dir=\"ltr\">d1</code></th></tr></thead>"
	"<tbody><tr><td>2 times</td><td>+1.00 / −0.50</td></tr></tbody></table></div></div>"
	"<!--EndFragment-->\n</body>\n</html>");

} // namespace

TEST_CASE("Ctrl+V saves an image as PNG whatever else the clipboard holds", "[clipboard]")
{
	QMimeData mimeData;
	mimeData.setImageData(testImage());
	CHECK(clipboardFileFormats(mimeData, ctrlV) == std::vector{ Png });

	mimeData.setHtml(QSL("<p>Text</p>"));
	mimeData.setText(QSL("Text"));
	CHECK(clipboardFileFormats(mimeData, ctrlV) == std::vector{ Png });
}

TEST_CASE("Ctrl+Shift+V saves an image without plain text as JPEG without asking", "[clipboard]")
{
	QMimeData mimeData;
	mimeData.setImageData(testImage());
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV) == std::vector{ Jpeg });

	// A browser's Copy Image
	mimeData.setHtml(QSL("<img src=\"https://example.com/picture.jpg\">"));
	mimeData.setUrls({ QUrl{ QSL("https://example.com/picture.jpg") } });
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV) == std::vector{ Jpeg });
}

TEST_CASE("Ctrl+Shift+V offers both image formats and the text ones for an image with text", "[clipboard]")
{
	QMimeData mimeData;
	mimeData.setImageData(testImage());
	mimeData.setHtml(QSL("<p>Text</p>"));
	mimeData.setText(QSL("Text"));
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV) == std::vector{ Png, Jpeg, Markdown, Html, PlainText });
}

TEST_CASE("Files on the clipboard are left to the file paste", "[clipboard]")
{
	QMimeData mimeData;
	mimeData.setUrls({ QUrl::fromLocalFile(QDir::tempPath()) });
	mimeData.setText(QDir::tempPath());
	CHECK(clipboardFileFormats(mimeData, ctrlV).empty());
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV).empty());
}

#ifdef _WIN32
TEST_CASE("Shell items without files on disk are left to the file paste", "[clipboard]")
{
	for (const char* format : { "Shell IDList Array", "FileGroupDescriptorW" })
	{
		INFO(format);
		QMimeData mimeData;
		mimeData.setData(QSL("application/x-qt-windows-mime;value=\"") + QString::fromLatin1(format) + QSL("\""), QByteArray{ 1, '\0' });
		mimeData.setText(QSL("Attachment.pdf"));
		CHECK(clipboardFileFormats(mimeData, ctrlV).empty());
	}
}
#endif

TEST_CASE("A web address on the clipboard does not count as files", "[clipboard]")
{
	QMimeData mimeData;
	mimeData.setUrls({ QUrl{ QSL("https://example.com/") } });
	CHECK(clipboardFileFormats(mimeData, ctrlV).empty());

	mimeData.setText(QSL("https://example.com/"));
	CHECK(clipboardFileFormats(mimeData, ctrlV) == std::vector{ PlainText });
}

TEST_CASE("HTML offers Markdown and HTML and plain text on both shortcuts", "[clipboard]")
{
	QMimeData mimeData;
	mimeData.setHtml(QSL("<p>Text</p>"));
	CHECK(clipboardFileFormats(mimeData, ctrlV) == std::vector{ Markdown, Html });

	mimeData.setText(QSL("Text"));
	CHECK(clipboardFileFormats(mimeData, ctrlV) == std::vector{ Markdown, Html, PlainText });
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV) == std::vector{ Markdown, Html, PlainText });
}

TEST_CASE("Ctrl+V saves Markdown as copied without asking", "[clipboard]")
{
	QMimeData mimeData;
	mimeData.setData(QSL("text/markdown"), "# Title\n");
	mimeData.setText(QSL("Title"));
	CHECK(clipboardFileFormats(mimeData, ctrlV) == std::vector{ Markdown });
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV) == std::vector{ Markdown, PlainText });

	mimeData.setHtml(QSL("<h1>Title</h1>"));
	CHECK(clipboardFileFormats(mimeData, ctrlV) == std::vector{ Markdown });
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV) == std::vector{ Markdown, Html, PlainText });
}

TEST_CASE("Plain text is saved as text without asking", "[clipboard]")
{
	QMimeData mimeData;
	mimeData.setText(QSL("Text"));
	CHECK(clipboardFileFormats(mimeData, ctrlV) == std::vector{ PlainText });
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV) == std::vector{ PlainText });
}

TEST_CASE("An empty clipboard offers nothing to save", "[clipboard]")
{
	QMimeData mimeData;
	CHECK(clipboardFileFormats(mimeData, ctrlV).empty());

	mimeData.setText({});
	CHECK(clipboardFileFormats(mimeData, ctrlShiftV).empty());
}

TEST_CASE("HTML is converted to GitHub Markdown", "[clipboard][save]")
{
	QMimeData mimeData;
	mimeData.setHtml(renderedMarkdownHtml);
	CHECK(QString::fromUtf8(savedFileContents(mimeData, Markdown, QSL("clipboard.md"))) == QSL(
		"### How the two relate\n\n"
		"Write `r = (signal + 0.1) / (base + 0.1)`. Then:\n\n"
		"- current: `d1 = r − 1`\n"
		"- **R1. Symmetric weights.** Today\n\n"
		"| Signal vs base | `d1` |\n"
		"| --- | --- |\n"
		"| 2 times | +1.00 / −0.50 |\n"));
}

TEST_CASE("Markdown as copied is saved unchanged", "[clipboard][save]")
{
	const QByteArray copiedMarkdown = "# Title\n\nText with **bold** and `code`: − ·\n";
	QMimeData mimeData;
	mimeData.setData(QSL("text/markdown"), copiedMarkdown);
	mimeData.setHtml(QSL("<h1>Something else</h1>"));
	CHECK(savedFileContents(mimeData, Markdown, QSL("clipboard.md")) == copiedMarkdown);
}

TEST_CASE("HTML is saved with its encoding declared", "[clipboard][save]")
{
	QMimeData mimeData;
	mimeData.setHtml(renderedMarkdownHtml);
	const QByteArray html = savedFileContents(mimeData, Html, QSL("clipboard.html"));
	CHECK(html.startsWith("<meta charset=\"utf-8\">\n"));
	CHECK(html.endsWith(renderedMarkdownHtml.toUtf8()));
}

TEST_CASE("Plain text is saved as UTF-8", "[clipboard][save]")
{
	QMimeData mimeData;
	mimeData.setText(QSL("d1 = r − 1\nd2 within ±1.67"));
	CHECK(savedFileContents(mimeData, PlainText, QSL("clipboard.txt")) == QSL("d1 = r − 1\nd2 within ±1.67").toUtf8());
}

TEST_CASE("Plain text gets the list numbers that only the HTML has", "[clipboard][save]")
{
	QMimeData mimeData;
	mimeData.setHtml(QSL(
		"<html>\n<body>\n<!--StartFragment--><ol dir=\"ltr\"><li>Open Catalog &gt; All, and search for <code dir=\"ltr\">2026</code>.</li>"
		"<li>If it's there, right-click it.</li></ol><!--EndFragment-->\n</body>\n</html>"));
	mimeData.setText(QSL("Open Catalog > All, and search for 2026.\nIf it's there, right-click it."));
	CHECK(savedFileContents(mimeData, PlainText, QSL("clipboard.txt")) == "1. Open Catalog > All, and search for 2026.\n2. If it's there, right-click it.");
}

TEST_CASE("An image is saved as PNG or JPEG", "[clipboard][save]")
{
	QMimeData mimeData;
	mimeData.setImageData(testImage());

	QImage png;
	CHECK(png.loadFromData(savedFileContents(mimeData, Png, QSL("clipboard.png")), "png"));
	CHECK(png.size() == testImage().size());

	QImage jpeg;
	CHECK(jpeg.loadFromData(savedFileContents(mimeData, Jpeg, QSL("clipboard.jpg")), "jpg"));
	CHECK(jpeg.size() == testImage().size());
}

TEST_CASE("A paste never overwrites an earlier one: the next file takes a number", "[clipboard][save]")
{
	QTemporaryDir dir;
	REQUIRE(dir.isValid());

	QMimeData mimeData;
	for (const QString& text : { QSL("first"), QSL("second"), QSL("third") })
	{
		mimeData.setText(text);
		REQUIRE_FALSE(saveClipboardAsNewFile(mimeData, PlainText, folderPathOf(dir)).has_value());
	}

	CHECK(fileContents(dir.filePath(QSL("clipboard.txt"))) == "first");
	CHECK(fileContents(dir.filePath(QSL("clipboard_1.txt"))) == "second");
	CHECK(fileContents(dir.filePath(QSL("clipboard_2.txt"))) == "third");
}
