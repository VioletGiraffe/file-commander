#include "rasterimage.h"

DISABLE_COMPILER_WARNINGS
#include <QFile>
#include <QImageReader>
RESTORE_COMPILER_WARNINGS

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
