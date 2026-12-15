#include "fileclipboard.h"

#include "filesystemhelperfunctions.h"
#include "shell/cshell.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "qtcore_helpers/qstring_helpers.hpp"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QImage>
#include <QImageWriter>
#include <QMimeData>
#include <QSaveFile>
#include <QTextDocument>
#include <QUrl>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <string>

#ifndef _WIN32
// Set on the clipboard's data by putFilesOnClipboard()
static constexpr char cutFilesProperty[] = "cut";
#endif

bool putFilesOnClipboard(const std::vector<CFileSystemObject>& files, const bool cut)
{
#ifndef _WIN32
	QList<QUrl> urls;
	urls.reserve((qsizetype)files.size());
	for (const CFileSystemObject& file : files)
		urls.push_back(QUrl::fromLocalFile(file.fullAbsolutePath()));

	auto* mime = new QMimeData;
	mime->setUrls(urls);
	mime->setProperty(cutFilesProperty, cut);
	QApplication::clipboard()->setMimeData(mime);
	return true;
#else
	std::vector<std::wstring> paths;
	paths.reserve(files.size());
	for (const CFileSystemObject& file : files)
		paths.push_back(toNativeSeparators(file.fullAbsolutePath()).toStdWString());

	return OsShell::putObjectsOnClipboard(paths, cut);
#endif
}

#ifndef _WIN32
Qt::DropAction clipboardFilesDropAction(const QMimeData& mimeData)
{
	return mimeData.property(cutFilesProperty).toBool() ? Qt::MoveAction : Qt::CopyAction;
}
#endif

static const QString markdownMimeType = QSL("text/markdown");

// Files on disk, or on Windows shell items that the shell's Paste turns into files
static bool clipboardHoldsFiles(const QMimeData& mimeData)
{
	const QList<QUrl> urls = mimeData.urls();
	if (std::any_of(urls.cbegin(), urls.cend(), [](const QUrl& url) { return url.isLocalFile(); }))
		return true;

#ifdef _WIN32
	// Items with no file on disk: a virtual folder's items, mail attachments, an archive's contents
	return mimeData.hasFormat(QSL("application/x-qt-windows-mime;value=\"Shell IDList Array\""))
		|| mimeData.hasFormat(QSL("application/x-qt-windows-mime;value=\"FileGroupDescriptorW\""));
#else
	return false;
#endif
}

std::vector<ClipboardFileFormat> clipboardFileFormats(const QMimeData& mimeData, const bool specialPaste)
{
	const bool hasMarkdown = mimeData.hasFormat(markdownMimeType);
	const bool hasHtml = mimeData.hasHtml();
	// Not hasText(): it counts URLs as text, such as the web address a browser's Copy Image adds
	const bool hasPlainText = (mimeData.hasFormat(QSL("text/plain")) || mimeData.hasFormat(QSL("text/plain;charset=utf-8"))) && !mimeData.text().isEmpty();

	std::vector<ClipboardFileFormat> textFormats;
	if (hasMarkdown || hasHtml)
		textFormats.push_back(ClipboardFileFormat::Markdown);
	if (hasHtml)
		textFormats.push_back(ClipboardFileFormat::Html);
	if (hasPlainText)
		textFormats.push_back(ClipboardFileFormat::PlainText);

	if (mimeData.hasImage())
	{
		if (!specialPaste)
			return { ClipboardFileFormat::Png };

		// A browser's Copy Image adds HTML with only an <img> tag, and no plain text
		if (!hasPlainText)
			return { ClipboardFileFormat::Jpeg };

		textFormats.insert(textFormats.begin(), { ClipboardFileFormat::Png, ClipboardFileFormat::Jpeg });
		return textFormats;
	}

	if (clipboardHoldsFiles(mimeData))
		return {};

	// Ctrl+V asks only when it would convert HTML to Markdown
	if (!specialPaste && hasMarkdown)
		return { ClipboardFileFormat::Markdown };

	return textFormats;
}

// Concatenated, not QString::arg: a %N inside the directory path would be substituted
static QString newClipboardFilePath(const QString& folderPath, const QString& extension)
{
	QString path = folderPath + QSL("clipboard") + extension;
	for (int i = 1; QFile::exists(path); ++i)
		path = folderPath + QSL("clipboard_") + QString::number(i) + extension;

	return path;
}

static std::optional<UserMessage> saveTextAsNewFile(const QByteArray& utf8Text, const QString& folderPath, const QString& extension)
{
	const QString filePath = newClipboardFilePath(folderPath, extension);
	QSaveFile file{ filePath };
	if (file.open(QIODevice::WriteOnly) && file.write(utf8Text) == utf8Text.size() && file.commit())
		return {};

	return UserMessage{ MessageSeverity::Error, QObject::tr("Failed to paste the text"), QObject::tr("Failed to save the text as %1: %2").arg(filePath, file.errorString()) };
}

static QByteArray clipboardMarkdown(const QMimeData& mimeData)
{
	if (mimeData.hasFormat(markdownMimeType))
		return mimeData.data(markdownMimeType);

	// toMarkdown() takes bold, italics and code from the system font each fragment matches, not from its format
	QTextDocument document;
	document.setHtml(mimeData.html());
	return document.toMarkdown(QTextDocument::MarkdownDialectGitHub).toUtf8();
}

// lossy: JPEG instead of PNG
static std::optional<UserMessage> saveImageAsNewFile(const QImage& image, const QString& folderPath, const bool lossy)
{
	const QString imagePath = newClipboardFilePath(folderPath, lossy ? QSL(".jpg") : QSL(".png"));
	QImageWriter writer(imagePath, lossy ? "jpg" : "png");
	if (lossy)
		writer.setQuality(80);
	else
		writer.setCompression(100); // Maximum zlib compression level for PNG; lossless, so there's no quality trade-off.

	if (writer.write(image))
		return {};

	// A failed write can leave a partial file under the name that was free.
	// The writer holds its file open until destroyed: Windows cannot remove an open file.
	writer.device()->close();
	QFile::remove(imagePath);
	return UserMessage{ MessageSeverity::Error, QObject::tr("Failed to paste the image"), QObject::tr("Failed to save the image as %1: %2").arg(imagePath, writer.errorString()) };
}

std::optional<UserMessage> saveClipboardAsNewFile(const QMimeData& mimeData, const ClipboardFileFormat format, const QString& folderPath)
{
	assert_r(folderPath.endsWith(nativeSeparator()));

	switch (format)
	{
	case ClipboardFileFormat::Png:
	case ClipboardFileFormat::Jpeg:
		return saveImageAsNewFile(qvariant_cast<QImage>(mimeData.imageData()), folderPath, format == ClipboardFileFormat::Jpeg);
	case ClipboardFileFormat::Markdown:
		return saveTextAsNewFile(clipboardMarkdown(mimeData), folderPath, QSL(".md"));
	case ClipboardFileFormat::Html:
		// The file is UTF-8, and a browser must not guess its encoding
		return saveTextAsNewFile("<meta charset=\"utf-8\">\n" + mimeData.html().toUtf8(), folderPath, QSL(".html"));
	case ClipboardFileFormat::PlainText:
		return saveTextAsNewFile(mimeData.text().toUtf8(), folderPath, QSL(".txt"));
	}

	assert_and_return_unconditional_r("Unknown ClipboardFileFormat", {});
}
