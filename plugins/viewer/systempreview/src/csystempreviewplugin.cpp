#include "csystempreviewplugin.h"

#include "csystempreviewer.h"
#include "csystempreviewviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QFileInfo>
#include <QMimeType>
RESTORE_COMPILER_WARNINGS

bool CSystemPreviewPlugin::canViewFile(const QString& fileName, const QMimeType& type) const
{
	const QFileInfo fileInfo(fileName);

	// The system has previewers and thumbnails for text and HTML too: the text viewer serves those better.
	// HTML is named on its own: Qt's MIME database does not derive it from text/plain.
	// RTF derives from text/plain, but its previewer shows the formatting.
	const bool isRtf = fileInfo.suffix().compare(QStringLiteral("rtf"), Qt::CaseInsensitive) == 0;
	if (!isRtf && (type.inherits(QStringLiteral("text/plain")) || type.inherits(QStringLiteral("text/html")) || type.inherits(QStringLiteral("application/xhtml+xml"))))
		return false;

	// Shortcuts are left to the text viewer: a shortcut to a program has no thumbnail (measured)
	if (fileInfo.suffix().compare(QStringLiteral("lnk"), Qt::CaseInsensitive) == 0)
		return false;

	return fileInfo.isFile() && (CSystemPreviewer::canPreview(fileName) || CSystemPreviewer::hasThumbnailProvider(fileName));
}

std::unique_ptr<CFileViewer> CSystemPreviewPlugin::createViewer()
{
	return std::make_unique<CSystemPreviewViewer>(*_proxy);
}

QString CSystemPreviewPlugin::name() const
{
	return QObject::tr("System preview plugin");
}

QString CSystemPreviewPlugin::category() const
{
	return ViewerCategory::SystemPreview;
}


uint32_t pluginInterfaceVersion()
{
	return PLUGIN_INTERFACE_VERSION;
}

CFileCommanderPlugin* createPlugin()
{
	return new CSystemPreviewPlugin;
}
