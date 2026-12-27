#include "cfolderviewerplugin.h"

#include "cfolderviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QFileInfo>
#include <QMimeType>
RESTORE_COMPILER_WARNINGS

// Of folder size scans. Measured on 2 physical cores: 252 ms with 2 threads and 208 ms with 5, for a folder of 102k files.
static constexpr uint32_t SizeScanThreads = 2;

bool CFolderViewerPlugin::canViewFile(const QString& fileName, const QMimeType& /*type*/) const
{
	return QFileInfo(fileName).isDir();
}

std::unique_ptr<CFileViewer> CFolderViewerPlugin::createViewer()
{
	if (!_sizeScanPool)
		_sizeScanPool.emplace(SizeScanThreads, "Folder size scan pool");

	return std::make_unique<CFolderViewer>(*_proxy, *_sizeScanPool);
}

QString CFolderViewerPlugin::name() const
{
	return QObject::tr("Folder viewer plugin");
}

QString CFolderViewerPlugin::category() const
{
	return QStringLiteral("folderviewer");
}


uint32_t pluginInterfaceVersion()
{
	return PLUGIN_INTERFACE_VERSION;
}

CFileCommanderPlugin* createPlugin()
{
	return new CFolderViewerPlugin;
}
