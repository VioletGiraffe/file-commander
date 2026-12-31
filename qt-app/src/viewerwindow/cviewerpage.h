#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

class CFileCommanderViewerPlugin;
class CFileViewer;
class QStackedWidget;

// Shows files in a plugin's viewer, as the last page of a stacked widget. While it is closed, the stacked widget shows its first page.
class CViewerPage final
{
public:
	// The stacked widget must outlive this object, and owns the viewer
	explicit CViewerPage(QStackedWidget& stackedWidget);

	// Loads the file into the viewer in place when the same plugin made it, otherwise replaces the viewer
	void showFile(CFileCommanderViewerPlugin& plugin, const QString& filePath);
	void close(); // Deletes the viewer
	[[nodiscard]] bool isOpen() const noexcept { return _viewer != nullptr; }

	// Null while closed
	[[nodiscard]] CFileViewer* viewer() const noexcept { return _viewer; }
	// Empty while closed
	[[nodiscard]] const QString& filePath() const noexcept { return _filePath; }

private:
	QStackedWidget& _stackedWidget;
	CFileCommanderViewerPlugin* _plugin = nullptr; // The plugin that created _viewer
	CFileViewer* _viewer = nullptr;
	QString _filePath;
};
