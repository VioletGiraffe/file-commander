#pragma once

#include "cfilecommanderplugin.h"
#include "cfileviewer.h"


#include <memory>

class QMimeType;

// Well-known values returned by CFileCommanderViewerPlugin::category(). Free-form so third-party plugins may define their own.
// The app special-cases only these: viewer selection tries every other category first, then SystemPreview, then Text.
namespace ViewerCategory {
	inline constexpr auto Text = "textviewer"; // The omnivorous fallback viewer, and the Shift+F3 target
	inline constexpr auto SystemPreview = "systempreview"; // The OS's previewers: they claim formats that a specialized viewer may also claim
}

class CFileCommanderViewerPlugin : public CFileCommanderPlugin
{
public:
	[[nodiscard]] virtual bool canViewFile(const QString& fileName, const QMimeType& type) const = 0;
	// Empty until the host loads a file into it
	[[nodiscard]] virtual std::unique_ptr<CFileViewer> createViewer() = 0;
	// A free-form classification (see ViewerCategory) used to order viewer selection
	[[nodiscard]] virtual QString category() const = 0;

	[[nodiscard]] PluginType type() const override;
};
