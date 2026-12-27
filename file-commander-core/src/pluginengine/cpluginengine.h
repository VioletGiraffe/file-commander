#pragma once

#include "plugininterface/cfilecommanderviewerplugin.h"
#include "plugininterface/cpluginproxy.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <memory>
#include <vector>

class QLibrary;
class CController;
class CPluginProxyImpl;
class CThumbnailProvider;

class CPluginEngine final
{
public:
	CPluginEngine(CController& controller, CThumbnailProvider& thumbnailProvider) noexcept;
	~CPluginEngine();

	CPluginEngine& operator=(const CPluginEngine& other) = delete;
	CPluginEngine(const CPluginEngine& other) = delete;

	struct PluginInfo
	{
		QString name;
		QString description; // Empty unless the plugin overrides CFileCommanderPlugin::description()
		CFileCommanderPlugin::PluginType type;
	};

	void loadPlugins();
	[[nodiscard]] std::vector<PluginInfo> activePluginInfo() const;
	// One list per plugin that registered Commands menu entries, in load order.
	[[nodiscard]] std::vector<std::vector<CPluginProxy::MenuTree>> toolMenuEntries() const;

	// Null for an empty path and for a file no viewer accepts.
	// An empty requiredCategory matches any viewer, in the order ViewerCategory states; a non-empty one restricts to viewers of that category().
	[[nodiscard]] CFileCommanderViewerPlugin* viewerForFile(const QString& path, const QString& requiredCategory = {}) const;

private:
	struct LoadedPlugin
	{
		LoadedPlugin(std::unique_ptr<QLibrary> module, std::unique_ptr<CPluginProxyImpl> proxy,
			std::unique_ptr<CFileCommanderPlugin> instance) noexcept;
		LoadedPlugin(LoadedPlugin&&) noexcept = default;
		~LoadedPlugin();

		// ~LoadedPlugin destroys the proxy first to retire its tasks while the instance and module are still alive.
		std::unique_ptr<QLibrary> module;
		std::unique_ptr<CPluginProxyImpl> proxy;
		std::unique_ptr<CFileCommanderPlugin> instance;
	};

	// Both outlive the engine: main declares them first
	CController& _controller;
	CThumbnailProvider& _thumbnailProvider;
	std::vector<LoadedPlugin> _plugins;
};
