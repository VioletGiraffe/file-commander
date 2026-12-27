#pragma once

#include "plugininterface/cfilecommanderviewerplugin.h"


// Submodule includes
#include "threading/cthreadpool.h"


#include <optional>

class CFolderViewerPlugin final : public CFileCommanderViewerPlugin
{
public:
	CFolderViewerPlugin() = default;

	[[nodiscard]] bool canViewFile(const QString& fileName, const QMimeType& type) const override;
	[[nodiscard]] std::unique_ptr<CFileViewer> createViewer() override;
	[[nodiscard]] QString name() const override;
	[[nodiscard]] QString category() const override;

private:
	// For the folder size scans of all viewers, and nothing else: a scan holds its pool's workers until it ends.
	// Created with the first viewer. Its tasks must not use the proxy, which is destroyed before this plugin.
	std::optional<CThreadPool> _sizeScanPool;
};
