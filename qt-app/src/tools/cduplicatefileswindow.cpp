#include "cduplicatefileswindow.h"

#include "cduplicatesetsmodel.h"
#include "cmainwindow.h"
#include "csortbydatatreeitem.h"
#include "progressdialogs/waitwithprogressdialog.h"

#include "ccontroller.h"
#include "cfilesystemobject.h"
#include "cpanel.h"
#include "duplicatefinder/cduplicatedeletioncheck.h"
#include "duplicatefinder/cduplicatefinder.h"
#include "duplicatefinder/cmarkedduplicateset.h"
#include "filelist/filetimetext.h"
#include "filesearchengine/filesearchquery.h"
#include "filesystemhelperfunctions.h"
#include "pluginengine/cpluginengine.h"
#include "plugininterface/cfilecommanderviewerplugin.h"
#include "settings.h"


// Submodule includes
#include "dialogs/csimpleprogressdialog.h"
#include "dialogs/messagedialog.h"
#include "paths/pathsyntax.h"
#include "qtcore_helpers/displayformatting.hpp"
#include "qtcore_helpers/qstring_helpers.hpp"
#include "utility/on_scope_exit.hpp"
#include "widgets/cpersistenceenabler.h"


DISABLE_COMPILER_WARNINGS
#include "ui_cduplicatefileswindow.h"

#include <QFileDialog>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QSet>
#include <QSettings>
#include <QShowEvent>
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <utility>

namespace {

enum CopiesColumn { CopyNameColumn, CopyFolderColumn, CopyDateColumn };

// On the name column. Qt::UserRole holds the path.
constexpr int fileIndexRole = Qt::UserRole + 1; // In DuplicateSet::files

// For a viewer that reads the whole file, on the UI thread: the largest files are found first
constexpr uint64_t maxPreviewedFileSize = 100 * 1024 * 1024;

} // namespace

CDuplicateFilesWindow::CDuplicateFilesWindow(CMainWindow& mainWindow, const QString& initialSearchInText, CController& controller, const CPluginEngine& pluginEngine) :
	QMainWindow{ nullptr },
	_mainWindow{ mainWindow },
	_controller{ controller },
	_pluginEngine{ pluginEngine },
	ui{ std::make_unique<Ui::CDuplicateFilesWindow>() }
{
	ui->setupUi(this);
	setAttribute(Qt::WA_DeleteOnClose);

	setUpLists();
	setUpMarking();
	_preview.emplace(*ui->previewStack);
	ui->mainSplitter->setStretchFactor(0, 5);
	ui->mainSplitter->setStretchFactor(1, 7);
	ui->copiesSplitter->setStretchFactor(0, 1);
	ui->copiesSplitter->setStretchFactor(1, 3);

	// Before the histories load: a combo box drops the items past its maximum
	for (CHistoryComboBox* field : { ui->nameToFind, ui->searchRoot })
		field->setMaxCount(FIELD_HISTORY_MAX_ENTRIES);
	ui->nameToFind->setSettingsKeyForHistoryPersistence(KEY_DUPLICATE_FILES_NAME_HISTORY);
	ui->nameToFind->lineEdit()->setPlaceholderText(tr("all files; example: *.jpg;*.png"));
	ui->searchRoot->setSettingsKeyForHistoryPersistence(KEY_FILE_SEARCH_ROOT_HISTORY);
	ui->searchRoot->setCurrentText(initialSearchInText);
	ui->excludedFolders->setText(QSettings{}.value(KEY_FILE_SEARCH_EXCLUDED_FOLDERS).toString());

	_resultsTimer = new QTimer{ this };
	_resultsTimer->setInterval(std::chrono::milliseconds{ 100 });
	connect(_resultsTimer, &QTimer::timeout, this, &CDuplicateFilesWindow::showNewResults);

	connect(ui->btnSearch, &QPushButton::clicked, this, [this] {
		if (_finder)
			_finder->cancel(); // The timer shows its completion
		else
			startSearch();
	});
	connect(ui->nameToFind, &CHistoryComboBox::itemActivated, ui->btnSearch, &QPushButton::click);
	connect(ui->searchRoot, &CHistoryComboBox::itemActivated, ui->btnSearch, &QPushButton::click);
	connect(ui->excludedFolders, &QLineEdit::returnPressed, ui->btnSearch, &QPushButton::click);
	connect(ui->btnSendToPanel, &QPushButton::clicked, this, &CDuplicateFilesWindow::sendResultsToPanel);

	enablePersistence(this, QSL("UI/DuplicateFilesWindow"));

	ui->nameToFind->setFocus();
	ui->nameToFind->lineEdit()->selectAll();
}

CDuplicateFilesWindow::~CDuplicateFilesWindow()
{
	// Text not edited here may be older than what another window has saved
	if (ui->excludedFolders->isModified())
		QSettings{}.setValue(KEY_FILE_SEARCH_EXCLUDED_FOLDERS, ui->excludedFolders->text());
}

void CDuplicateFilesWindow::showEvent(QShowEvent* event)
{
	QMainWindow::showEvent(event);

	// Spontaneous: the window is coming back from being minimized, and keeps its sorting
	if (event->spontaneous())
		return;

	// CPersistenceEnabler's filter restored the headers before this, sort indicators included. A sorting lasts only as long as its window.
	ui->setsList->header()->setSortIndicator(CDuplicateSetsModel::BytesToFreeColumn, Qt::DescendingOrder);
	ui->copiesList->header()->setSortIndicator(-1, Qt::AscendingOrder); // The order of DuplicateSet::files
}

void CDuplicateFilesWindow::setUpLists()
{
	_sets = new CDuplicateSetsModel{ this };
	ui->setsList->setModel(_sets);
	QHeaderView* setsHeader = ui->setsList->header();
	setsHeader->setStretchLastSection(false);
	for (int column = 0; column < CDuplicateSetsModel::NumberOfColumns; ++column)
		setsHeader->setSectionResizeMode(column, column == CDuplicateSetsModel::NameColumn ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
	setsHeader->setResizeContentsPrecision(0); // The rows on screen only: a long list would be measured again at every change
	ui->setsList->setSortingEnabled(true); // showEvent() sets the column

	connect(ui->setsList->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this](const QModelIndex& current) {
		if (current.isValid() && !_updatingLists)
			showSet(current.row());
	});
	connect(ui->setsList, &QAbstractItemView::activated, this, [this](const QModelIndex& index) {
		goToFile(_sets->setAt(index.row()).files.front().fullAbsolutePath());
	});

	ui->copiesList->setHeaderLabels({ tr("Name"), tr("Folder"), tr("Date") });
	QHeaderView* copiesHeader = ui->copiesList->header();
	copiesHeader->setStretchLastSection(false);
	copiesHeader->setSectionResizeMode(CopyFolderColumn, QHeaderView::Stretch);
	copiesHeader->setSectionResizeMode(CopyDateColumn, QHeaderView::ResizeToContents);
	ui->copiesList->setSortingEnabled(true);

	connect(ui->copiesList, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem* item) {
		goToFile(item->data(CopyNameColumn, Qt::UserRole).toString());
	});
}

void CDuplicateFilesWindow::startSearch()
{
	const QString nameFilter = ui->nameToFind->currentText();
	const QString searchIn = ui->searchRoot->currentText();
	FileSearchQuery query{
		.roots = rootsFromSearchInField(searchIn, _controller.activePanel().currentDirPathPosix()),
		.excludedFolders = excludedFolderFiltersFromSearchField(ui->excludedFolders->text()),
		.nameFilters = nameFiltersFromSearchField(nameFilter, false)
	};
	if (query.roots.isEmpty())
	{
		setStatusText(tr("Enter a folder to search in"), Qt::ElideRight);
		return;
	}

	clearResults();
	_finder = std::make_unique<CDuplicateFinder>(std::move(query));
	_resultsTimer->start();

	ui->nameToFind->addToHistory(nameFilter);
	if (searchInFieldTextBelongsInHistory(searchIn))
		ui->searchRoot->addToHistory(searchIn);

	ui->btnSearch->setText(tr("Stop"));
	updateControls();
	setWindowTitle(nameFilter.isEmpty() ? tr("Duplicate files") : tr("Duplicate files: %1").arg(nameFilter));
	ui->setsList->setFocus();
}

void CDuplicateFilesWindow::showNewResults()
{
	CDuplicateFinder::Batch batch = _finder->take();
	_sets->addSets(std::move(batch.sets));
	if (_sets->rowCount() > 0 && !ui->setsList->currentIndex().isValid())
		ui->setsList->setCurrentIndex(_sets->index(0, CDuplicateSetsModel::NameColumn));

	if (batch.completion)
	{
		_resultsTimer->stop();
		_finder.reset();
		ui->btnSearch->setText(tr("Search"));
		updateControls();
		setStatusText(duplicateSearchCompletionText(*batch.completion, _sets->totals()), Qt::ElideRight);
		return;
	}

	const QString path = toNativeSeparators(batch.currentPath);
	if (batch.percentCompared)
		setStatusText(tr("Comparing (%1%): %2").arg(QString::number(*batch.percentCompared), path), Qt::ElideMiddle);
	else
		setStatusText(tr("Looking for files: %1").arg(path), Qt::ElideMiddle);
}

void CDuplicateFilesWindow::showSet(const int row)
{
	const DuplicateSet& set = _sets->setAt(row);

	QList<QTreeWidgetItem*> items;
	items.reserve(static_cast<qsizetype>(set.files.size()));
	for (size_t i = 0; i < set.files.size(); ++i)
	{
		const CFileSystemObject& file = set.files[i];
		auto* item = new CSortByDataTreeItem;
		item->setText(CopyNameColumn, file.fullName().toString());
		item->setData(CopyNameColumn, Qt::UserRole, file.fullAbsolutePath());
		item->setData(CopyNameColumn, fileIndexRole, static_cast<qulonglong>(i));
		item->setCheckState(CopyNameColumn, _sets->markedSetAt(row).isMarked(i) ? Qt::Checked : Qt::Unchecked);
		item->setText(CopyFolderColumn, toNativeSeparators(file.parentDirPath()));
		item->setText(CopyDateColumn, fileTimeText(file.modificationTime(), FileTimeTextLength::Long));
		item->setData(CopyDateColumn, Qt::UserRole, static_cast<qulonglong>(file.modificationTime()));

		const QString path = toNativeSeparators(file.fullAbsolutePath());
		item->setToolTip(CopyNameColumn, path);
		item->setToolTip(CopyFolderColumn, path);
		items.push_back(item);
	}
	ui->copiesList->clear();
	// While sorting is enabled without a sort column, QTreeWidget adds a list of items in reverse
	ui->copiesList->setSortingEnabled(false);
	ui->copiesList->addTopLevelItems(items);
	ui->copiesList->setSortingEnabled(true);

	showPreview(_sets->markedSetAt(row));
}

void CDuplicateFilesWindow::showPreview(const CMarkedDuplicateSet& markedSet)
{
	const DuplicateSet& set = markedSet.set();
	// Any copy will do: their contents are the same. A listed copy may have been deleted since the search.
	// Preferably an unmarked one: a viewer can hold its file open, and the marked ones may be on their way to the trash.
	QString path;
	for (size_t i = 0; i < set.files.size(); ++i)
	{
		if ((path.isEmpty() || !markedSet.isMarked(i)) && CFileSystemObject{ set.files[i].fullAbsolutePath() }.exists())
		{
			path = set.files[i].fullAbsolutePath();
			if (!markedSet.isMarked(i))
				break;
		}
	}

	CFileCommanderViewerPlugin* plugin = _pluginEngine.viewerForFile(path);
	const bool readsFileAsShown = plugin && (plugin->category() == ViewerCategory::SystemPreview || plugin->category() == ViewerCategory::Text);
	const bool tooLarge = plugin && !readsFileAsShown && set.fileSize() > maxPreviewedFileSize;
	ui->noPreviewLabel->setText(tooLarge ? tr("The file is too large to preview") : tr("No preview"));
	if (plugin && !tooLarge)
		_preview->showFile(*plugin, path);
	else
		_preview->close();
}

void CDuplicateFilesWindow::clearResults()
{
	_sets->clear(); // The view reports no change of the current row when its model is reset
	ui->copiesList->clear();
	_preview->close();
	ui->noPreviewLabel->setText(tr("No preview"));
	updateControls();
}

void CDuplicateFilesWindow::setUpMarking()
{
	auto* menu = new QMenu{ this };
	menu->addAction(tr("All but the newest in each set"), this, [this] { changeAllMarks(&CMarkedDuplicateSet::markAllButNewest); });
	menu->addAction(tr("All but the oldest in each set"), this, [this] { changeAllMarks(&CMarkedDuplicateSet::markAllButOldest); });
	menu->addAction(tr("Copies in a folder..."), this, &CDuplicateFilesWindow::markFilesInChosenFolder);
	menu->addSeparator();
	menu->addAction(tr("Unmark all"), this, [this] { changeAllMarks(&CMarkedDuplicateSet::unmarkAll); });
	ui->btnMark->setMenu(menu);

	connect(ui->copiesList, &QTreeWidget::itemChanged, this, &CDuplicateFilesWindow::copyChecked);
	connect(ui->btnDeleteMarked, &QPushButton::clicked, this, &CDuplicateFilesWindow::deleteMarkedFiles);
	updateControls();
}

void CDuplicateFilesWindow::showMarksOfCurrentSet()
{
	const QModelIndex current = ui->setsList->currentIndex();
	if (!current.isValid())
		return;

	_updatingLists = true;
	const CMarkedDuplicateSet& set = _sets->markedSetAt(current.row());
	for (int i = 0; i < ui->copiesList->topLevelItemCount(); ++i)
	{
		QTreeWidgetItem* item = ui->copiesList->topLevelItem(i);
		const bool marked = set.isMarked(static_cast<size_t>(item->data(CopyNameColumn, fileIndexRole).toULongLong()));
		item->setCheckState(CopyNameColumn, marked ? Qt::Checked : Qt::Unchecked);
	}
	_updatingLists = false;
}

void CDuplicateFilesWindow::copyChecked(QTreeWidgetItem* item)
{
	if (_updatingLists)
		return;

	const auto fileIndex = static_cast<size_t>(item->data(CopyNameColumn, fileIndexRole).toULongLong());
	if (!_sets->setMarked(ui->setsList->currentIndex().row(), fileIndex, item->checkState(CopyNameColumn) == Qt::Checked))
	{
		showMarksOfCurrentSet();
		ui->markedLabel->setText(tr("One copy has to stay unmarked")); // The status shows the progress while a search runs
		return;
	}
	updateControls();
}

void CDuplicateFilesWindow::changeAllMarks(const std::function<void (CMarkedDuplicateSet& set)>& changeMarks)
{
	_sets->changeAllMarks(changeMarks);
	showMarksOfCurrentSet();
	updateControls();
}

void CDuplicateFilesWindow::markFilesInChosenFolder()
{
	const QTreeWidgetItem* currentCopy = ui->copiesList->currentItem() ? ui->copiesList->currentItem() : ui->copiesList->topLevelItem(0);
	const QString startFolder = currentCopy ? parentFolderOf(currentCopy->data(CopyNameColumn, Qt::UserRole).toString()).toString() : QString{};
	const QString folder = QFileDialog::getExistingDirectory(this, tr("Mark the copies in this folder and below it"), startFolder);
	if (folder.isEmpty())
		return;

	const uint64_t markedBefore = _sets->markedTotals().files;
	changeAllMarks([folderPath = withTrailingSeparator(normalizedAbsolutePath(folder))](CMarkedDuplicateSet& set) { set.markFilesInFolder(folderPath); });
	if (_sets->markedTotals().files == markedBefore)
		ui->markedLabel->setText(tr("No more copies to mark in this folder"));
}

void CDuplicateFilesWindow::updateControls()
{
	const CDuplicateSetsModel::MarkedTotals marked = _sets->markedTotals();
	ui->markedLabel->setText(marked.files > 0 ? tr("Marked: %1").arg(fileSizeToString(marked.bytes)) : QString{});
	ui->btnDeleteMarked->setText(marked.files > 0 ? tr("Delete marked (%1)...").arg(marked.files) : tr("Delete marked..."));
	ui->btnDeleteMarked->setEnabled(marked.files > 0 && !_finder && !_deleting);
	ui->btnDeleteMarked->setToolTip(marked.files > 0 && _finder ? tr("Available when the search has finished or been stopped") : QString{});
	ui->btnSearch->setEnabled(!_deleting);
}

void CDuplicateFilesWindow::deleteMarkedFiles()
{
	if (_mainWindow.movingFilesToTrash())
	{
		// The check below could count on a copy that is about to go
		setStatusText(tr("Another window is still moving duplicates to the %1").arg(trashName()), Qt::ElideRight);
		return;
	}

	const CDuplicateSetsModel::MarkedTotals marked = _sets->markedTotals();
	const QString question = tr("Move the marked files to the %1?\nFiles: %2, %3. At least one copy of each file stays.")
		.arg(trashName(), QString::number(marked.files), fileSizeToString(marked.bytes));
	if (!MessageDialog::question(this, tr("Delete marked files"), question, { tr("Move to %1").arg(trashName()) }))
		return;

	CDuplicateDeletionCheck check{ _sets->duplicatesToDelete() };
	if (!waitWithProgressDialog(this, tr("Delete marked files"), tr("Checking that the files have not changed since the search..."),
		[&check] { return check.finished(); }, [&check](CSimpleProgressDialog& dialog) { dialog.setValue(check.percent()); }))
	{
		return;
	}
	if (!check.result())
	{
		setStatusText(tr("The files could not be checked. Nothing was deleted."), Qt::ElideRight);
		return;
	}

	const QStringList paths = check.result()->safePaths, skippedPaths = check.result()->skippedPaths;
	if (paths.isEmpty())
	{
		showSkippedFiles(skippedPaths);
		return;
	}

	_deleting = true;
	updateControls();
	setStatusText(tr("Moving files to the %1...").arg(trashName()), Qt::ElideRight);
	_mainWindow.moveFilesToTrash(paths, [window = QPointer{ this }, paths, skippedPaths](const QStringList& remainingPaths) {
		if (window) // It can be closed meanwhile
			window->onDeletionFinished(paths, remainingPaths, skippedPaths);
	});
}

void CDuplicateFilesWindow::onDeletionFinished(const QStringList& paths, const QStringList& remainingPaths, const QStringList& skippedPaths)
{
	const QSet<QString> remaining{ remainingPaths.cbegin(), remainingPaths.cend() };
	QStringList deletedPaths;
	for (const QString& path : paths)
	{
		if (!remaining.contains(path))
			deletedPaths.push_back(path);
	}

	_deleting = false;
	{
		// The current row passes over the sets being removed: only the one it ends on is shown
		_updatingLists = true;
		EXEC_ON_SCOPE_EXIT([this] { _updatingLists = false; });
		_sets->removeFiles(deletedPaths);
	}
	if (_sets->rowCount() == 0)
		clearResults();
	else if (const QModelIndex current = ui->setsList->currentIndex(); current.isValid())
		showSet(current.row());
	else
		ui->setsList->setCurrentIndex(_sets->index(0, CDuplicateSetsModel::NameColumn));
	updateControls();

	QString status = tr("Files moved to the %1: %2.").arg(trashName(), QString::number(deletedPaths.size()));
	if (!remainingPaths.isEmpty())
		status += ' ' + tr("Files not moved: %1.").arg(remainingPaths.size());
	setStatusText(status, Qt::ElideRight);

	if (!skippedPaths.isEmpty())
		showSkippedFiles(skippedPaths);
}

void CDuplicateFilesWindow::showSkippedFiles(const QStringList& paths)
{
	QStringList nativePaths;
	for (const QString& path : paths)
		nativePaths.push_back(toNativeSeparators(path));
	MessageDialog::notice(this, tr("Files not deleted"),
		tr("Files skipped: %1. They or their copies have changed since the search, or it is not certain that a separate copy stays.").arg(paths.size()), nativePaths.join('\n'));
}

void CDuplicateFilesWindow::goToFile(const QString& path)
{
	_controller.goToItem(_controller.activePanelPosition(), CFileSystemObject{ path });
	_mainWindow.activateWindow();
}

void CDuplicateFilesWindow::sendResultsToPanel()
{
	if (_sets->rowCount() == 0)
		return;

	_controller.showSearchResults(_controller.activePanelPosition(), _sets->filePaths());
	_mainWindow.activateWindow();
}

// The status alternates between paths and sentences, which want different ends of the text kept
void CDuplicateFilesWindow::setStatusText(const QString& text, const Qt::TextElideMode elideMode)
{
	ui->statusLabel->setElideMode(elideMode);
	ui->statusLabel->setText(text);
}
