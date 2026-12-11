#include "rasterimage.h"

DISABLE_COMPILER_WARNINGS
#include <QFile>
#include <QImageReader>
RESTORE_COMPILER_WARNINGS

QImage readRasterImage(const QString& path, QString& errorText)
{
	QFile file{ path };
	if (!file.open(QFile::ReadOnly))
	{
		errorText = file.errorString();
		return {};
	}

	// A device: a reader given a name it cannot open retries it with every format's extension appended
	QImageReader reader{ &file };
	// format() is the handler that recognized the content, whatever the extension
	// QtSvg lays out text through the font database, which aborts the process without a QGuiApplication
	if (reader.format().startsWith("svg"))
	{
		errorText = QStringLiteral("SVG images are not supported");
		return {};
	}

	QImage image = reader.read();
	if (image.isNull())
		errorText = reader.errorString();
	return image;
}
