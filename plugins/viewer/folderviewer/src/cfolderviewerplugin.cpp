#include "cfolderviewerplugin.h"

#include "cfolderviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QFileInfo>
#include <QMimeType>
RESTORE_COMPILER_WARNINGS

bool CFolderViewerPlugin::canViewFile(const QString& fileName, const QMimeType& /*type*/) const
{
	return QFileInfo(fileName).isDir();
}

std::unique_ptr<CFileViewer> CFolderViewerPlugin::createViewer()
{
	return std::make_unique<CFolderViewer>(*_proxy);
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
