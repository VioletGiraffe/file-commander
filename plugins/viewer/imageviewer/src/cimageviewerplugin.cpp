#include "cimageviewerplugin.h"

#include "cimageviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QDebug>
#include <QFileInfo>
#include <QImageReader>
#include <QList>
#include <QMimeDatabase>
#include <QSet>
RESTORE_COMPILER_WARNINGS

#include <algorithm>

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

bool CImageViewerPlugin::canViewFile(const QString& fileName, const QMimeType& /*type*/) const
{
	// QImageReader retries a path it cannot open with every format's extension appended: for "folder/", it would read "folder/.png"
	if (!QFileInfo(fileName).isFile())
		return false;

	// An image type Qt has no reader for goes to the other viewers, even when a Qt reader accepts the content:
	// Qt's TIFF reader accepts camera raw files that are TIFF inside (CR2, NEF, DNG, ARW).
	static const QSet<QString> readerTypes = qtReaderMimeTypes();
	// The suffix is checked too: a reader may declare a MIME type the database does not know (image/x-icns, where the database has image/icns)
	static const QList<QByteArray> readerFormats = QImageReader::supportedImageFormats();

	const QMimeType typeByExtension = QMimeDatabase().mimeTypeForFile(fileName, QMimeDatabase::MatchExtension);
	if (typeByExtension.name().startsWith(QStringLiteral("image/")))
	{
		const auto hasReader = [](const QString& name) { return readerTypes.contains(name); };
		const bool qtReadsType = hasReader(typeByExtension.name()) || std::ranges::any_of(typeByExtension.aliases(), hasReader)
			|| readerFormats.contains(QFileInfo(fileName).suffix().toLower().toLatin1());
		if (!qtReadsType)
			return false;
	}

	return QImageReader(fileName).canRead();
}

std::unique_ptr<CFileViewer> CImageViewerPlugin::createViewer()
{
	return std::make_unique<CImageViewer>(*_proxy);
}

QString CImageViewerPlugin::name() const
{
	return QObject::tr("Image viewer plugin");
}

QString CImageViewerPlugin::category() const
{
	return QStringLiteral("imageviewer");
}


uint32_t pluginInterfaceVersion()
{
	return PLUGIN_INTERFACE_VERSION;
}

CFileCommanderPlugin* createPlugin()
{
	return new CImageViewerPlugin;
}
