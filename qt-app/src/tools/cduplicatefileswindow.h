#pragma once

#include "viewerwindow/cviewerpage.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QMainWindow>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <memory>
#include <optional>

namespace Ui {
class CDuplicateFilesWindow;
}

class QTimer;

class CController;
class CDuplicateFinder;
class CDuplicateSetsModel;
class CMainWindow;
class CMarkedDuplicateSet;
class CPluginEngine;

class QTreeWidgetItem;

// Searches for files with identical contents: the sets found on the left, the copies of the current one and their preview on the right.
// The copies can be marked, and the marked ones moved to the trash.
// Deletes itself on close.
class CDuplicateFilesWindow final : public QMainWindow
{
public:
	// Must be destroyed before pluginEngine: the preview is plugin code.
	// ~CMainWindow deletes it if it is still open: see CMainWindow::trackToolWindow.
	CDuplicateFilesWindow(CMainWindow& mainWindow, const QString& initialSearchInText, CController& controller, const CPluginEngine& pluginEngine);
	~CDuplicateFilesWindow() override;

	[[nodiscard]] const CViewerPage& preview() const noexcept { return *_preview; }

private:
	void showEvent(QShowEvent* event) override;

	void setUpLists();
	void startSearch();
	void showNewResults();
	void showSet(int row);
	void showPreview(const CMarkedDuplicateSet& markedSet);
	void clearResults();

	void setUpMarking();
	// Puts the model's marks into the copies' check boxes
	void showMarksOfCurrentSet();
	void copyChecked(QTreeWidgetItem* item);
	void changeAllMarks(const std::function<void (CMarkedDuplicateSet& set)>& changeMarks);
	void markFilesInChosenFolder();
	void updateControls();

	void deleteMarkedFiles();
	// skippedPaths: the marked files that didn't pass the check
	void onDeletionFinished(const QStringList& paths, const QStringList& remainingPaths, const QStringList& skippedPaths);
	void showSkippedFiles(const QStringList& paths);

	void goToFile(const QString& path);
	void sendResultsToPanel();
	void setStatusText(const QString& text, Qt::TextElideMode elideMode);

private:
	CMainWindow& _mainWindow;
	CController& _controller;
	const CPluginEngine& _pluginEngine;

	std::unique_ptr<Ui::CDuplicateFilesWindow> ui;
	CDuplicateSetsModel* _sets = nullptr;
	std::optional<CViewerPage> _preview;

	QTimer* _resultsTimer = nullptr; // Runs while a search does
	std::unique_ptr<CDuplicateFinder> _finder; // Null while no search runs

	bool _deleting = false; // The trash operation runs. No search can start meanwhile.
	bool _updatingLists = false; // The lists' signals are not the user's actions
};
