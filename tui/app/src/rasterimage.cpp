#include "rasterimage.h"

DISABLE_COMPILER_WARNINGS
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QList>
#include <QMimeDatabase>
#include <QMimeType>
#include <QSet>
RESTORE_COMPILER_WARNINGS

#include <algorithm>

RasterImage readRasterImage(const QString& path)
{
	QFile file{ path };
	if (!file.open(QFile::ReadOnly))
		return { .errorText = file.errorString() };

	// A device: a reader given a name it cannot open retries it with every format's extension appended
	QImageReader reader{ &file };
	reader.setAutoTransform(true);
	// format() is the handler that recognized the content, whatever the extension
	RasterImage result{ .format = reader.format() };
	if (result.format.isEmpty())
		result.errorText = QStringLiteral("The file is not an image");
	// QtSvg lays out text through the font database, which aborts the process without a QGuiApplication
	else if (result.format.startsWith("svg"))
		result.errorText = QStringLiteral("SVG images are not supported");
	else
	{
		result.image = reader.read();
		if (result.image.isNull())
			result.errorText = reader.errorString();
	}
	return result;
}

QImage scaledInSrgb(const QImage& image, const QSize size)
{
	QImage result = image;
	if (size != image.size())
	{
		result = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		result.setColorSpace(image.colorSpace()); // QImage::scaled() does not document keeping it
	}
	// Changes nothing without a colour space: the image is then taken as sRGB
	result.convertToColorSpace(QColorSpace::SRgb, QImage::Format_ARGB32_Premultiplied);
	result.convertTo(QImage::Format_ARGB32_Premultiplied);
	return result;
}

QRgb compositedOver(const QRgb background, const QRgb premultiplied) noexcept
{
	const int transparency = 255 - qAlpha(premultiplied);
	const auto channel = [transparency](const int pixel, const int back) { return pixel + (back * transparency + 127) / 255; };
	return qRgb(channel(qRed(premultiplied), qRed(background)), channel(qGreen(premultiplied), qGreen(background)), channel(qBlue(premultiplied), qBlue(background)));
}

// The MIME types of the image formats Qt reads, under every name the MIME database knows them by, and their parent types:
// a .pnm (image/x-portable-anymap) holds one of the PBM, PGM and PPM formats
static QSet<QString> qtReaderMimeTypes()
{
	const QMimeDatabase database;
	QSet<QString> names;
	for (const QByteArray& readerTypeName : QImageReader::supportedMimeTypes())
	{
		names.insert(QString::fromLatin1(readerTypeName));
		const QMimeType type = database.mimeTypeForName(QString::fromLatin1(readerTypeName));
		if (!type.isValid())
			continue;

		names.insert(type.name());
		for (const QString& name : type.aliases() + type.allAncestors())
			names.insert(name);
	}
	return names;
}

// Shares its type and suffix tests with CImageViewerPlugin::canViewFile, which fcterm cannot link.
// The plugin applies them only to an image/* extension and accepts any other file by its content.
bool hasQtReadableImageExtension(const QString& path)
{
	static const QSet<QString> readerTypes = qtReaderMimeTypes();
	// A reader may declare a MIME type the database does not know (image/x-icns, where the database has image/icns)
	static const QList<QByteArray> readerFormats = QImageReader::supportedImageFormats();

	// Only an image type: readerTypes holds the ancestors of SVG's type too, text/plain among them
	const QMimeType typeByExtension = QMimeDatabase{}.mimeTypeForFile(path, QMimeDatabase::MatchExtension);
	const auto hasReader = [](const QString& name) { return readerTypes.contains(name); };
	if (typeByExtension.name().startsWith(QStringLiteral("image/")) && (hasReader(typeByExtension.name()) || std::ranges::any_of(typeByExtension.aliases(), hasReader)))
		return true;
	return readerFormats.contains(QFileInfo{ path }.suffix().toLower().toLatin1());
}
