#include "cduplicatefileswindow.h"

#include "cduplicatesetsmodel.h"
#include "csortbydatatreeitem.h"

#include "ccontroller.h"
#include "cfilesystemobject.h"
#include "cpanel.h"
#include "duplicatefinder/cduplicatefinder.h"
#include "filelist/filetimetext.h"
#include "filesearchengine/filesearchquery.h"
#include "filesystemhelperfunctions.h"
#include "pluginengine/cpluginengine.h"
#include "plugininterface/cfilecommanderviewerplugin.h"
#include "settings.h"


// Submodule includes
#include "qtcore_helpers/qstring_helpers.hpp"
#include "widgets/cpersistenceenabler.h"


DISABLE_COMPILER_WARNINGS
#include "ui_cduplicatefileswindow.h"

#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QSettings>
#include <QShowEvent>
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <utility>

namespace {

enum CopiesColumn { CopyNameColumn, CopyFolderColumn, CopyDateColumn };

// Most viewers read the whole file on the UI thread, and the text viewer accepts any file. The largest files are found first.
constexpr uint64_t maxPreviewedFileSize = 100 * 1024 * 1024;

} // namespace

CDuplicateFilesWindow::CDuplicateFilesWindow(QWidget& mainWindow, const QString& initialSearchInText, CController& controller, const CPluginEngine& pluginEngine) :
	QMainWindow{ nullptr },
	_mainWindow{ mainWindow },
	_controller{ controller },
	_pluginEngine{ pluginEngine },
	ui{ std::make_unique<Ui::CDuplicateFilesWindow>() }
{
	ui->setupUi(this);
	setAttribute(Qt::WA_DeleteOnClose);

	setUpLists();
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
		if (current.isValid())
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
	for (const CFileSystemObject& file : set.files)
	{
		auto* item = new CSortByDataTreeItem;
		item->setText(CopyNameColumn, file.fullName().toString());
		item->setData(CopyNameColumn, Qt::UserRole, file.fullAbsolutePath());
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

	showPreview(set);
}

void CDuplicateFilesWindow::showPreview(const DuplicateSet& set)
{
	// Any copy will do: their contents are the same. A listed copy may have been deleted since the search.
	const auto copy = std::ranges::find_if(set.files, [](const CFileSystemObject& file) { return CFileSystemObject{ file.fullAbsolutePath() }.exists(); });
	const QString path = copy != set.files.end() ? copy->fullAbsolutePath() : QString{};

	CFileCommanderViewerPlugin* plugin = _pluginEngine.viewerForFile(path);
	const bool tooLarge = plugin && set.fileSize() > maxPreviewedFileSize && plugin->category() != ViewerCategory::SystemPreview;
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
