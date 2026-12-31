#pragma once

#include "viewerwindow/cviewerpage.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QMainWindow>
RESTORE_COMPILER_WARNINGS

#include <memory>
#include <optional>

namespace Ui {
class CDuplicateFilesWindow;
}

class QTimer;

class CController;
class CDuplicateFinder;
class CDuplicateSetsModel;
class CPluginEngine;
struct DuplicateSet;

// Searches for files with identical contents: the sets found on the left, the copies of the current one and their preview on the right.
// Deletes itself on close.
class CDuplicateFilesWindow final : public QMainWindow
{
public:
	// Must be destroyed before pluginEngine: the preview is plugin code.
	// ~CMainWindow deletes it if it is still open: see CMainWindow::trackToolWindow.
	CDuplicateFilesWindow(QWidget& mainWindow, const QString& initialSearchInText, CController& controller, const CPluginEngine& pluginEngine);
	~CDuplicateFilesWindow() override;

	[[nodiscard]] const CViewerPage& preview() const noexcept { return *_preview; }

private:
	void showEvent(QShowEvent* event) override;

	void setUpLists();
	void startSearch();
	void showNewResults();
	void showSet(int row);
	void showPreview(const DuplicateSet& set);
	void clearResults();

	void goToFile(const QString& path);
	void sendResultsToPanel();
	void setStatusText(const QString& text, Qt::TextElideMode elideMode);

private:
	QWidget& _mainWindow;
	CController& _controller;
	const CPluginEngine& _pluginEngine;

	std::unique_ptr<Ui::CDuplicateFilesWindow> ui;
	CDuplicateSetsModel* _sets = nullptr;
	std::optional<CViewerPage> _preview;

	QTimer* _resultsTimer = nullptr; // Runs while a search does
	std::unique_ptr<CDuplicateFinder> _finder; // Null while no search runs
};
