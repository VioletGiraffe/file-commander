#include "cpluginengine.h"
#include "cpluginproxyimpl.h"

#include "plugininterface/cfilecommanderviewerplugin.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QLibrary>
#include <QMimeDatabase>
RESTORE_COMPILER_WARNINGS

CPluginEngine::CPluginEngine(CController& controller, CThumbnailProvider& thumbnailProvider) noexcept :
	_controller(controller), _thumbnailProvider(thumbnailProvider)
{
}

CPluginEngine::~CPluginEngine() = default;

CPluginEngine::LoadedPlugin::LoadedPlugin(std::unique_ptr<QLibrary> module_, std::unique_ptr<CPluginProxyImpl> proxy_,
	std::unique_ptr<CFileCommanderPlugin> instance_) noexcept :
	module(std::move(module_)), proxy(std::move(proxy_)), instance(std::move(instance_))
{
}

CPluginEngine::LoadedPlugin::~LoadedPlugin()
{
	proxy.reset();
	instance.reset();
}

void CPluginEngine::loadPlugins()
{
#if defined _WIN32
	const QString pluginExtension = QStringLiteral(".dll");
#elif defined __linux__ || defined __FreeBSD__
	const QString pluginExtension = QStringLiteral(".so");
#elif defined __APPLE__
	const QString pluginExtension = QStringLiteral(".1.dylib"); // The name qt-app.pro copies plugins into the bundle under
#else
#error
#endif
	QDir fileCommanderDir(QCoreApplication::applicationDirPath());

	const auto pluginPaths(fileCommanderDir.entryInfoList(QStringList{"*plugin_*" + pluginExtension + "*"}, QDir::Files | QDir::NoDotAndDotDot));
	for (const QFileInfo& path: pluginPaths)
	{
		if (path.isSymLink())
			continue;

		const auto absolutePath = path.absoluteFilePath();
		auto pluginModule = std::make_unique<QLibrary>(absolutePath);

		const auto interfaceVersionFunc = reinterpret_cast<decltype(pluginInterfaceVersion)*>(pluginModule->resolve("pluginInterfaceVersion"));
		if (!interfaceVersionFunc)
		{
			qWarning().noquote() << QStringLiteral("Skipping %1: exports no pluginInterfaceVersion, so it predates the version check").arg(absolutePath);
			continue;
		}

		if (const uint32_t pluginVersion = interfaceVersionFunc(); pluginVersion != PLUGIN_INTERFACE_VERSION)
		{
			qWarning().noquote() << QStringLiteral("Skipping %1: plugin interface version %2, this build requires %3").arg(absolutePath).arg(pluginVersion).arg(PLUGIN_INTERFACE_VERSION);
			continue;
		}

		const auto createFunc = reinterpret_cast<decltype(createPlugin)*>(pluginModule->resolve("createPlugin"));
		if (!createFunc)
		{
			qWarning().noquote() << QStringLiteral("Skipping %1: exports no createPlugin").arg(absolutePath);
			continue;
		}

		auto plugin = std::unique_ptr<CFileCommanderPlugin>{createFunc()};
		if (!plugin)
		{
			qWarning().noquote() << QStringLiteral("Skipping %1: createPlugin returned nothing").arg(absolutePath);
			continue;
		}

		auto proxy = std::make_unique<CPluginProxyImpl>(_controller, _thumbnailProvider);
		plugin->setProxy(proxy.get()); // Runs the plugin's proxySet(), so the proxy must be complete by now
		qInfo().noquote() << QStringLiteral("Loaded plugin \"%1\" (%2)").arg(plugin->name(), absolutePath);
		_plugins.emplace_back(std::move(pluginModule), std::move(proxy), std::move(plugin));
	}
}

std::vector<CPluginEngine::PluginInfo> CPluginEngine::activePluginInfo() const
{
	std::vector<PluginInfo> info;
	info.reserve(_plugins.size());
	for (const auto& plugin: _plugins)
	{
		assert_r(plugin.instance);
		info.push_back({ plugin.instance->name(), plugin.instance->description(), plugin.instance->type() });
	}

	return info;
}

std::vector<std::vector<CPluginProxy::MenuTree>> CPluginEngine::toolMenuEntries() const
{
	std::vector<std::vector<CPluginProxy::MenuTree>> entries;
	for (const auto& plugin: _plugins)
	{
		if (!plugin.proxy->toolMenuEntries().empty())
			entries.push_back(plugin.proxy->toolMenuEntries());
	}

	return entries;
}

CFileCommanderViewerPlugin* CPluginEngine::viewerForFile(const QString& path, const QString& requiredCategory) const
{
	if (path.isEmpty())
		return nullptr;

	const auto type = QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchContent);
	qInfo() << "Selecting a viewer plugin for" << path;
	qInfo() << "File type:" << type.name() << ", aliases:" << type.aliases();

	// The fallback categories claim broadly, so they must not shadow a more specific viewer: they are used only when nothing more
	// specific claims the file. This keeps selection independent of _plugins order.
	CFileCommanderViewerPlugin* systemPreviewFallback = nullptr;
	CFileCommanderViewerPlugin* textFallback = nullptr;
	for (const auto& plugin : _plugins)
	{
		if (plugin.instance->type() != CFileCommanderPlugin::Viewer)
			continue;

		auto* viewer = static_cast<CFileCommanderViewerPlugin*>(plugin.instance.get());
		assert_r(viewer);
		if (!viewer)
			continue;

		const QString category = viewer->category();
		if (!requiredCategory.isEmpty() && category != requiredCategory)
			continue;

		if (!viewer->canViewFile(path, type))
			continue;

		if (category == ViewerCategory::SystemPreview)
		{
			if (!systemPreviewFallback)
				systemPreviewFallback = viewer;

			continue;
		}

		if (category == ViewerCategory::Text)
		{
			if (!textFallback)
				textFallback = viewer;

			continue;
		}

		qInfo() << viewer->name() << "selected";
		return viewer;
	}

	CFileCommanderViewerPlugin* const fallback = systemPreviewFallback ? systemPreviewFallback : textFallback;
	if (fallback)
		qInfo() << fallback->name() << "selected";

	return fallback;
}
