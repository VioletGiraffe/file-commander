#include "cpanelwidget.h"

#include "cbreadcrumbbar.h"
#include "cdrivebar.h"
#include "columns.h"
#include "cvolumeusagebar.h"
#include "fileclipboard.h"
#include "filecontextmenu.h"
#include "filelistwidget/cfilelistfilterdialog.h"
#include "filelistwidget/cfileflowview.h"
#include "filelistwidget/model/cfilelistmodel.h"
#include "tabviewstates.h"

#include "cmainwindow.h"
#include "iconprovider/ciconprovider.h"
#include "themes/theme.h"

#include "favoritelocationseditor/cfavoritelocationseditor.h"
#include "favoritelocationseditor/cfavoritelocationspopup.h"

#include "cfilesystemobject.h"
#include "fileoperationlaunch.h"
#include "pluginengine/cthumbnailprovider.h"
#include "settings.h"
#include "shell/cshell.h"
#include "filesystemhelperfunctions.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "directoryscan/thinioqstring.h"
#include "fileoperations/fileoperationtexts.h"
#include "fileoperations/fileoperationtypes.h"
#include "fileoperations/inlinerename.h"
#include "fileoperationsui/usermessagebox.h"
#include "paths/pathsyntax.h"
#include "qtcore_helpers/displayformatting.hpp"
#include "qtcore_helpers/qstring_hash.hpp"
#include "shelloperations/cshelloperationrunner.h"
#include "shelloperations/shellfileoperations.h"
#include "theme/cstylefixups.h"
#include "theme/cthemecontroller.h"
#include "theme/ctintedsvgiconengine.h"
#include "timing/ctimeelapsed.h"
#include "utils/naturalsorting/cnaturalsorterqcollator.h"
#include "widgets/cfadingnotice.h"
#include "widgets/ctabstrip.h"
#include "widgets/widgetutils.h"


#include <3rdparty/ankerl/unordered_dense.h>

DISABLE_COMPILER_WARNINGS
#include "ui_cpanelwidget.h"

#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QCoreApplication>
#include <QDebug>
#include <QHeaderView>
#include <QHelpEvent>
#include <QItemSelectionModel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPolygon>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSettings>
#include <QShortcut>
#include <QSizePolicy>
#include <QSpacerItem>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QWheelEvent>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

// Set while the panel is the active one. themes/stylesheet.cpp has rules for it.
static constexpr char activePanelProperty[] = "activePanel";

// The inner line of a double frame is this far inside the outer one
static constexpr int doubleFrameLineOffset = 3;

// How long a row must stay on screen before it requests its thumbnail
static constexpr std::chrono::milliseconds thumbnailDwell{ 150 };

// Both lines and the gap between them included
[[nodiscard]] static int flatFrameWidth(const Theme& theme)
{
	return theme.panelFrame == PanelFrame::Double ? doubleFrameLineOffset + 1 : 1;
}

// A frame's line, `inset` px inside its outer line `outer`. Where the current tab is open into the frame, the line runs up around it.
[[nodiscard]] static QPolygon frameLine(const QRect& outer, const std::optional<QRect>& openTab, const int inset)
{
	const QRect box = outer.adjusted(inset, inset, -inset, -inset);
	QPolygon line;
	line << box.bottomLeft() << box.topLeft();
	if (openTab)
	{
		const QRect tab = openTab->adjusted(inset, inset, -inset, 0);
		line << QPoint{ tab.left(), box.top() } << tab.topLeft() << tab.topRight() << QPoint{ tab.right(), box.top() };
	}
	line << box.topRight() << box.bottomRight();
	return line;
}

CPanelWidget::CPanelWidget(QWidget *parent) noexcept :
	QWidget(parent),
	ui(new Ui::CPanelWidget)
{
	ui->setupUi(this);
	_view = ui->_detailsView;
	for (IFileListView* view : fileListViews())
		view->setInteraction(_fileListInteraction);
	setAttribute(Qt::WA_StyledBackground); // A QWidget subclass paints no stylesheet background or border without it

	ui->_infoLabel->clear();
	ui->_driveInfoLabel->clear();
	ui->_driveUsageBar->hide();
	assert_r(connect(ui->_driveButtonsWidget, &CDriveBar::volumeClicked, this, [this](const uint64_t volumeId) {
		if (const auto message = _controller->switchToVolume(_panelPosition, volumeId))
			showUserMessage(this, *message);

		_view->itemView().setFocus();
	}));
	// Looked up on request: the menu and the tooltip show the volume as it is now, not as it was when the button was made
	assert_r(connect(ui->_driveButtonsWidget, &CDriveBar::volumeContextMenuRequested, this, [this](const uint64_t volumeId) {
		if (const std::optional<VolumeInfo> volume = _controller->volumeInfoById(volumeId))
			FileContextMenu::showForVolume(*volume, this, *_shellOperations);
	}));
	ui->_driveButtonsWidget->setVolumeToolTipBuilder([this](const uint64_t volumeId) {
		const std::optional<VolumeInfo> volume = _controller->volumeInfoById(volumeId);
		return volume ? volumeToolTip(*volume) : QString{};
	});

	const auto dimTextColor = [] { return QApplication::palette().color(QPalette::PlaceholderText); };
	ui->_btnFavs->setIcon(tintedSvgIcon(QSL(":/theme/star.svg"), dimTextColor));
	ui->_btnToRoot->setIcon(tintedSvgIcon(QSL(":/theme/go_to_root.svg"), dimTextColor));

	assert_r(connect(ui->_breadcrumbBar, &CBreadcrumbBar::pathEntered, this, &CPanelWidget::goToEnteredPath));
	assert_r(connect(ui->_breadcrumbBar, &CBreadcrumbBar::editingCancelled, this, [this] { _view->itemView().setFocus(); }));
	assert_r(connect(ui->_breadcrumbBar, &CBreadcrumbBar::goToAncestorRequested, this, [this](const QString& ancestorPath, const QString& childOnPath) {
		_view->itemView().setFocus();
		// The cursor goes to the folder the path led through, where it still exists
		if (const CFileSystemObject child{ childOnPath }; child.exists())
			_controller->goToItem(_panelPosition, child);
		else
			_controller->setPath(_panelPosition, ancestorPath, refreshCauseOther);
	}));
	assert_r(connect(ui->_breadcrumbBar, &CBreadcrumbBar::folderMenuRequested, this, &CPanelWidget::fillFolderMenu));

	assert_r(connect(&_fileListInteraction, &CFileListInteraction::contextMenuRequested, this, &CPanelWidget::showContextMenuForItems));
	assert_r(connect(&_fileListInteraction, &CFileListInteraction::keyPressed, this, &CPanelWidget::fileListViewKeyPressed));
	assert_r(connect(&_fileListInteraction, &CFileListInteraction::itemMiddleClicked, this, &CPanelWidget::onItemMiddleClicked));

	const auto showFavoritesUnderButton = [this] { showFavoriteLocationsPopup(ui->_btnFavs->mapToGlobal(ui->_btnFavs->rect().bottomLeft())); };
	assert_r(connect(ui->_driveInfoLabel, &CClickableLabel::doubleClicked, this, &CPanelWidget::showFavoriteLocationsPopup));
	assert_r(connect(ui->_btnFavs, &QPushButton::clicked, this, showFavoritesUnderButton));
	new QShortcut(QKeySequence(QSL("Ctrl+D")), this, showFavoritesUnderButton, Qt::WidgetWithChildrenShortcut);
	assert_r(connect(ui->_btnToRoot, &QToolButton::clicked, this, &CPanelWidget::toRoot));

	_filterDialog = new CFileListFilterDialog(ui->_viewStack);
	assert_r(connect(_filterDialog, &CFileListFilterDialog::filterTextEdited, this, &CPanelWidget::filterTextEdited));
	assert_r(connect(_filterDialog, &CFileListFilterDialog::filterTextConfirmed, this, &CPanelWidget::filterTextConfirmed));
	ui->_viewStack->installEventFilter(_filterDialog);

	_fileListInteraction.addEventObserver(this);

	_thumbnailDwellTimer = new QTimer{ this };
	_thumbnailDwellTimer->setSingleShot(true);
	_thumbnailDwellTimer->setTimerType(Qt::CoarseTimer);
	assert_r(connect(_thumbnailDwellTimer, &QTimer::timeout, this, &CPanelWidget::requestDwelledThumbnails));

	_oldFrameHoldTimer = new QTimer{ this };
	_oldFrameHoldTimer->setSingleShot(true);
	_oldFrameHoldTimer->setInterval(100);
	assert_r(connect(_oldFrameHoldTimer, &QTimer::timeout, this, &CPanelWidget::endOldFrameHold));

	_flattenedListingProgressNotice = new CFadingNotice{ ui->_viewStack };
	_progressPollTimer = new QTimer{ this };
	_progressPollTimer->setInterval(250); // The first update waits an interval, so a quick listing shows no notice
	assert_r(connect(_progressPollTimer, &QTimer::timeout, this, &CPanelWidget::showBackgroundProgress));

	_frameGlow = std::make_unique<CGlowUnderlay>(*this, [this] { return frameGlow(); });
	// A TabsOnFrame frame runs around the current tab
	assert_r(connect(ui->_tabBar, &CTabStrip::currentTabGeometryChanged, this, &CPanelWidget::updateFrame));

	onSettingsChanged();

	applyTheme();
	assert_r(connect(&CThemeController::instance(), &CThemeController::themeChanged, this, &CPanelWidget::applyTheme));

	new QShortcut(QKeySequence(Qt::Key_Space), this, SLOT(onSpacePressed()), nullptr, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(Qt::Key_Insert), this, SLOT(invertCurrentItemSelection()), nullptr, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Ctrl+C")), this, SLOT(copySelectionToClipboard()), nullptr, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Ctrl+X")), this, SLOT(cutSelectionToClipboard()), nullptr, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Ctrl+V")), this, SLOT(pasteSelectionFromClipboard()), nullptr, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Ctrl+Shift+V")), this, [this] { pasteSelectionFromClipboard(true); }, Qt::WidgetWithChildrenShortcut);

	for (int i = 1; i <= 9; ++i)
		new QShortcut(QKeySequence(QSL("Ctrl+%1").arg(i)), this, [this, i] { switchToTabByPosition(i - 1); }, Qt::WidgetWithChildrenShortcut);
}

CPanelWidget::~CPanelWidget() noexcept
{
	if (_iconProvider)
		_iconProvider->removeIconsChangedListener(this);
	if (_thumbnailProvider)
		_thumbnailProvider->removeThumbnailsChangedListener(this);

	// The views call into _fileListInteraction, which is destroyed before QWidget deletes the children
	delete ui->_viewStack;
	delete ui;
}

void CPanelWidget::init(CController* controller, CShellOperationRunner& shellOperations, CIconProvider& iconProvider, CThumbnailProvider& thumbnailProvider)
{
	assert_debug_only(controller);
	_controller = controller;
	_shellOperations = &shellOperations;
	_iconProvider = &iconProvider;
	_thumbnailProvider = &thumbnailProvider;

	_iconProvider->addIconsChangedListener(this);
	_thumbnailProvider->addThumbnailsChangedListener(this);
}

void CPanelWidget::setFocusToFileList(const Qt::FocusReason reason)
{
	_view->itemView().setFocus(reason);
}

void CPanelWidget::focusPathNavigatorWithPathSelected()
{
	ui->_breadcrumbBar->startEditing();
}

void CPanelWidget::setShownAsActivePanel(const bool active)
{
	for (IFileListView* view : fileListViews())
		view->setShownAsActivePanel(active);

	if (property(activePanelProperty).toBool() == active)
		return;

	setProperty(activePanelProperty, active);
	// A stylesheet matches property selectors only while polishing a widget; the tabs and the drive buttons have rules on this panel's property too
	std::vector<QWidget*> widgets{ this };
	for (const QWidget* buttonParent : std::array<const QWidget*, 2>{ ui->_tabBar, ui->_driveButtonsWidget })
	{
		for (QPushButton* button : buttonParent->findChildren<QPushButton*>(Qt::FindDirectChildrenOnly))
			widgets.push_back(button);
	}
	for (QWidget* widget : widgets)
	{
		style()->unpolish(widget);
		style()->polish(widget);
	}
	ui->_breadcrumbBar->setShownAsActive(active);
	ui->_driveUsageBar->setShownAsActive(active);
	updateFrame();
}

void CPanelWidget::paintEvent(QPaintEvent* /*event*/)
{
	const Theme& theme = appliedTheme();
	if (theme.structure != ThemeStructure::Flat)
		return; // the stylesheet draws the border of a rounded panel

	const FlatFrame frame = flatFrame();
	const bool active = property(activePanelProperty).toBool();
	const CBasePalette& palette = theme.palette;
	const bool tabsOnFrame = theme.panelLayout == PanelLayout::TabsOnFrame;
	QPainter painter{ this };
	// Covers the inside of the frame: the glow, which an ancestor paints, must show outside it only
	if (tabsOnFrame)
		painter.fillPath(outlineOf(frame), active && theme.fileList.activeBackground.isValid() ? theme.fileList.activeBackground : palette.surface);

	painter.setPen(active ? palette.accent : palette.border);
	const int lineCount = theme.panelFrame == PanelFrame::Double ? 2 : 1;
	for (int line = 0; line < lineCount; ++line)
	{
		const int inset = line * doubleFrameLineOffset;
		painter.drawPolygon(frameLine(frame.outerLine, frame.openTab, inset));
		if (frame.closedTab)
			painter.drawPolygon(frameLine(*frame.closedTab, std::nullopt, inset));
	}

	if (tabsOnFrame)
	{
		// Midway between the file list and the drives, from one side's innermost line to the other's
		const int y = (ui->_viewStack->geometry().bottom() + ui->driveRowLayout->geometry().top()) / 2;
		const int inset = flatFrameWidth(theme);
		painter.setPen(palette.borderStrong);
		painter.drawLine(frame.outerLine.left() + inset, y, frame.outerLine.right() - inset, y);
	}
}

void CPanelWidget::saveTabViewStates() const
{
	TabViewStates states;
	states.reserve(_tabs.size());
	for (int i = 0; i < (int)_tabs.size(); ++i)
		states.emplace_back(tabIdAt(i), viewStateOfTab(i));

	::saveTabViewStates(_panelPosition, states);
}

int CPanelWidget::thumbnailSize() const
{
	return _model->thumbnailSize();
}

// The view's icon size for rows showing thumbnails of this size; invalid for the style's icons
[[nodiscard]] static QSize viewIconSize(const int thumbnailSize)
{
	return thumbnailSize > 0 ? QSize{ thumbnailSize, thumbnailSize } : QSize{};
}

void CPanelWidget::setThumbnailSize(const int size)
{
	PanelTab& tab = activeTab();
	assert_and_return_r(tab.viewMode != FileListViewMode::Brief && (size > 0 || tab.viewMode == FileListViewMode::Details), );
	if (size == _model->thumbnailSize())
		return;

	(tab.viewMode == FileListViewMode::Details ? tab.detailsThumbnailSize : tab.thumbnailViewSize) = size;
	_model->setThumbnailSize(size);
	QAbstractItemView& view = _view->itemView();
	view.setIconSize(viewIconSize(size));
	view.scrollTo(view.currentIndex());
}

void CPanelWidget::stepThumbnailSize(const int steps)
{
	if (viewMode() == FileListViewMode::Brief)
		return;

	// -1: icons, in the details view only
	const int current = thumbnailSize();
	const int position = current == 0 ? -1 : (int)(std::lower_bound(thumbnailSizes.begin(), thumbnailSizes.end(), current) - thumbnailSizes.begin());
	const int firstPosition = viewMode() == FileListViewMode::Details ? -1 : 0;
	const int newPosition = std::clamp(position + steps, firstPosition, (int)thumbnailSizes.size() - 1);
	setThumbnailSize(newPosition < 0 ? 0 : thumbnailSizes[(size_t)newPosition]);
}

FileListViewMode CPanelWidget::viewMode() const
{
	return _tabs[(size_t)_activeTab].viewMode;
}

void CPanelWidget::setViewMode(const FileListViewMode mode)
{
	PanelTab& tab = activeTab();
	if (tab.viewMode == mode)
		return;

	const QAbstractItemView& viewOnScreen = _view->itemView();
	const bool viewHadFocus = viewOnScreen.hasFocus() || viewOnScreen.isAncestorOf(QApplication::focusWidget());
	saveActiveTabViewState();
	tab.viewMode = mode;
	showActiveTabInItsView();

	QAbstractItemView& view = _view->itemView();
	_view->restoreScrollPosition(std::exchange(tab.scrollPosition, {}));
	view.scrollTo(view.currentIndex());
	if (viewHadFocus)
		view.setFocus();
}

void CPanelWidget::requestThumbnailAfterDwell(const qulonglong itemHash)
{
	if (!_itemsInThumbnailDwell.insert(itemHash).second)
		return;

	const std::chrono::milliseconds dwell = _thumbnailDwellSkipped ? std::chrono::milliseconds{ 0 } : thumbnailDwell;
	_thumbnailDwells.push_back({ itemHash, std::chrono::steady_clock::now() + dwell });
	if (!_thumbnailDwellTimer->isActive())
		_thumbnailDwellTimer->start(dwell);
}

void CPanelWidget::skipThumbnailDwellUntilNextPaint()
{
	// Zero dwells queued behind longer ones in progress would break the order of _thumbnailDwells
	_thumbnailDwells.clear();
	_itemsInThumbnailDwell.clear();
	_thumbnailDwellTimer->stop();

	_thumbnailDwellSkipped = true;
	_view->callAfterNextPaint([this] { _thumbnailDwellSkipped = false; });
}

void CPanelWidget::requestDwelledThumbnails()
{
	const auto now = std::chrono::steady_clock::now();
	const QAbstractItemView& view = _view->itemView();
	// The view is hidden while quick view takes the panel's place
	const QRect visibleArea = view.isVisible() ? view.viewport()->rect() : QRect{};
	while (!_thumbnailDwells.empty() && _thumbnailDwells.front().end <= now)
	{
		const qulonglong itemHash = _thumbnailDwells.front().itemHash;
		_thumbnailDwells.pop_front();
		_itemsInThumbnailDwell.erase(itemHash);

		const QModelIndex index = _model->indexByHash(itemHash);
		if (index.isValid() && view.visualRect(index).intersects(visibleArea))
			_model->requestThumbnail(index);
	}

	if (!_thumbnailDwells.empty())
		_thumbnailDwellTimer->start(std::chrono::ceil<std::chrono::milliseconds>(_thumbnailDwells.front().end - now));
}

TabViewState CPanelWidget::viewStateOfTab(int index) const
{
	// A tab's stored layout is only refreshed when switching away from it or from the details view, so for the active one the view's is newer
	const PanelTab& tab = _tabs[(size_t)index];
	return TabViewState{
		.columnLayout = index == _activeTab && tab.viewMode == FileListViewMode::Details ? ui->_detailsView->columnLayout() : tab.columnLayout,
		.viewMode = tab.viewMode,
		.detailsThumbnailSize = tab.detailsThumbnailSize,
		.thumbnailViewSize = tab.thumbnailViewSize
	};
}

QString CPanelWidget::currentDirPathNative() const
{
	return _controller->panel(_panelPosition).currentDirPathNative();
}

Panel CPanelWidget::panelPosition() const
{
	return _panelPosition;
}

void CPanelWidget::initPanel(Panel p)
{
	assert_r(_panelPosition == Panel::UnknownPanel && _tabs.empty());
	_panelPosition = p;

	for (IFileListView* view : fileListViews())
	{
		view->itemView().installEventFilter(this);
		view->itemView().viewport()->installEventFilter(this);
	}

	ui->_tabBar->installEventFilter(this); // For the tabs' tooltips, and for the frame, which runs along the strip's bottom
	assert_r(connect(ui->_tabBar, &CTabStrip::currentChanged, this, &CPanelWidget::onTabBarCurrentChanged));
	assert_r(connect(ui->_tabBar, &CTabStrip::tabCloseRequested, this, &CPanelWidget::onTabBarCloseRequested));
	assert_r(connect(ui->_tabBar, &CTabStrip::tabMoved, this, &CPanelWidget::onTabBarTabMoved));
	assert_r(connect(ui->_tabBar, &CTabStrip::customContextMenuRequested, this, &CPanelWidget::showContextMenuForTab));

	// Mirror however many tabs CController restored for this side (usually one, but persisted multi-tab state may have more).
	const std::vector<qulonglong> ids = _controller->tabIds(p);
	const qulonglong activeId = _controller->activeTabId(p);

	const TabViewStates storedStates = loadTabViewStates(p);
	// With no state read, the side's legacy header state applies to every tab, sorting included
	const LegacySideHeaderState legacyState = storedStates.empty() ? loadLegacySideHeaderState(p) : LegacySideHeaderState{};
	const auto restoredViewState = [&](qulonglong tabId) {
		const auto stored = std::find_if(storedStates.cbegin(), storedStates.cend(), [tabId](const auto& state) { return state.first == tabId; });
		return stored != storedStates.cend() ? stored->second : TabViewState{ .columnLayout = legacyState.columnLayout };
	};

	int activeIndex = 0;
	for (const qulonglong id : ids)
	{
		if (legacyState.sorting)
			_controller->setTabSorting(p, id, legacyState.sorting->first, legacyState.sorting->second);

		if (const int index = appendTab(id, restoredViewState(id)); id == activeId)
			activeIndex = index;
	}
	{
		const QSignalBlocker block(ui->_tabBar);
		ui->_tabBar->setCurrentIndex(activeIndex);
	}
	activateTab(activeIndex);
	updateTabBarVisibility();

	// Replaces the legacy state at once: a later start would otherwise migrate its sorting again, over newer sorting
	if (legacyState.sorting)
		saveTabViewStates();

	_controller->setPanelContentsChangedListener(p, this);
	_controller->setVolumesChangedListener(this);
	_controller->setCurrentItemChangedListener(p, this);
}

int CPanelWidget::appendTab(const qulonglong tabId, const TabViewState& viewState)
{
	PanelTab& tab = _tabs.emplace_back();
	tab.model = new CFileListModel(_iconProvider, {}, this);
	tab.model->setThumbnailProvider(_thumbnailProvider);
	tab.viewMode = viewState.viewMode;
	// Stored sizes are not checked against the offered range
	const auto withinOfferedRange = [](const int size) { return std::clamp(size, thumbnailSizes.front(), thumbnailSizes.back()); };
	tab.detailsThumbnailSize = viewState.detailsThumbnailSize == 0 ? 0 : withinOfferedRange(viewState.detailsThumbnailSize);
	tab.thumbnailViewSize = withinOfferedRange(viewState.thumbnailViewSize);
	tab.model->setThumbnailSize(tab.shownThumbnailSize());
	tab.model->setDropHandler([this](const QList<QUrl>& urls, Qt::DropAction action, const QString& destinationPath) {
		return dropUrls(urls, action, destinationPath);
	});
	assert_r(connect(tab.model, &CFileListModel::itemEdited, this, &CPanelWidget::renameItem));
	assert_r(connect(tab.model, &CFileListModel::thumbnailMissing, this, &CPanelWidget::requestThumbnailAfterDwell));
	assert_r(connect(tab.model, &QAbstractItemModel::modelAboutToBeReset, &_fileListInteraction, &CFileListInteraction::modelAboutToBeReset));
	assert_r(connect(tab.model, &CFileListModel::sorted, this, [this]() {
		QAbstractItemView& view = _view->itemView();
		view.scrollTo(view.currentIndex());
	}));
	// Only the model on screen is sorted by the header
	assert_r(connect(tab.model, &CFileListModel::sorted, this, [this, model = tab.model, tabId]() {
		if (model == _model)
			_controller->setTabSorting(_panelPosition, tabId, sortFieldOf(model->sortColumn()), model->sortOrder());
	}));

	const CPanel& coreTab = _controller->tabById(_panelPosition, tabId);
	tab.model->sort(columnOf(coreTab.sortField()), coreTab.sortOrder());
	tab.columnLayout = viewState.columnLayout;

	// Each tab owns its selection model (parented to the widget, not the view) so it survives the view->setModel() swaps.
	tab.selectionModel = new QItemSelectionModel(tab.model, this);
	assert_r(connect(tab.selectionModel, &QItemSelectionModel::selectionChanged, this, &CPanelWidget::selectionChanged));
	assert_r(connect(tab.selectionModel, &QItemSelectionModel::currentChanged, this, &CPanelWidget::currentItemChanged));

	int index = 0;
	{
		const QSignalBlocker block(ui->_tabBar);
		index = ui->_tabBar->addTab(QString());
		ui->_tabBar->setTabData(index, tabId);
	}
	updateTabText(index);
	return index;
}

void CPanelWidget::activateTab(int index)
{
	assert_and_return_r(index >= 0 && index < (int)_tabs.size(), );
	_activeTab = index;
	PanelTab& tab = _tabs[(size_t)index];
	_model = tab.model;
	_selectionModel = tab.selectionModel;
	showActiveTabInItsView();

	// The filter box is shared by the tabs: it shows only while this tab has a filter.
	// Without one, the box keeps its last text for showFilterEditor() to offer again.
	const QString nameFilter = _controller->tabById(_panelPosition, tabIdAt(index)).nameFilter();
	if (!nameFilter.isEmpty())
		_filterDialog->setText(nameFilter);
	_filterDialog->setVisible(!nameFilter.isEmpty());

	// Show the now-active panel's contents immediately (the CPanel may also refresh asynchronously on activation).
	fillFromPanel(refreshCauseOther);
	// setModel() left another tab's scroll position, which a refresh keeps
	if (!_view->restoreScrollPosition(std::exchange(tab.scrollPosition, {})))
		_view->itemView().scrollTo(_view->itemView().currentIndex());

	// A TabsOnFrame frame runs around the active tab
	updateFrame();

	emit activeTabChanged();
}

void CPanelWidget::saveActiveTabViewState()
{
	if (_activeTab < 0 || _activeTab >= (int)_tabs.size())
		return;

	PanelTab& tab = activeTab();
	if (tab.viewMode == FileListViewMode::Details)
		tab.columnLayout = ui->_detailsView->columnLayout();
	tab.scrollPosition = _view->scrollPosition();
}

// setModel() gives the view, and a tree view's header, selection models that nothing deletes
static void deleteUnusedSelectionModels(QAbstractItemView& view)
{
	QList<QAbstractItemView*> views = view.findChildren<QAbstractItemView*>();
	views.push_back(&view);
	for (QItemSelectionModel* const selectionModel : view.findChildren<QItemSelectionModel*>())
	{
		if (std::none_of(views.cbegin(), views.cend(), [selectionModel](const QAbstractItemView* user) { return user->selectionModel() == selectionModel; }))
			delete selectionModel;
	}
}

void CPanelWidget::showActiveTabInItsView()
{
	// A model change closes the rename editor, and the focus in a closing editor would leave the panel
	if (QAbstractItemView& viewOnScreen = _view->itemView(); viewOnScreen.isAncestorOf(QApplication::focusWidget()))
		viewOnScreen.setFocus();

	const PanelTab& tab = activeTab();
	const bool details = tab.viewMode == FileListViewMode::Details;
	_model->setThumbnailSize(tab.shownThumbnailSize());

	IFileListView& view = viewFor(tab.viewMode);
	QAbstractItemView& itemView = view.itemView();
	// A view off screen would follow every change of the model
	if (QAbstractItemView& otherView = viewFor(details ? FileListViewMode::Thumbnails : FileListViewMode::Details).itemView(); otherView.model())
	{
		otherView.setModel(nullptr);
		deleteUnusedSelectionModels(otherView);
	}

	// setModel() sorts the new model by the header's sort indicator (a direct call, not a signal): the indicator must hold this tab's sort first
	if (details)
		showSortIndicatorOfModel();
	else
		ui->_flowView->setArrangement(tab.viewMode == FileListViewMode::Thumbnails ? CFileFlowView::Arrangement::Tiles : CFileFlowView::Arrangement::Brief);

	itemView.setModel(_model);
	itemView.setSelectionModel(_selectionModel);
	deleteUnusedSelectionModels(itemView);

	if (details)
		ui->_detailsView->applyColumnLayout(tab.columnLayout);
	itemView.setIconSize(viewIconSize(_model->thumbnailSize()));

	_view = &view;
	ui->_viewStack->setCurrentWidget(&itemView);
	ui->_viewStack->setFocusProxy(&itemView); // For the filter box, which gives the focus back to its parent
	// The switch raised the view over them
	_filterDialog->raise();
	_flattenedListingProgressNotice->raise();

	skipThumbnailDwellUntilNextPaint();
}

void CPanelWidget::showSortIndicatorOfModel()
{
	// Signals blocked: the indicator change would sort the model again
	QHeaderView* header = ui->_detailsView->header();
	const QSignalBlocker blocker(header);
	header->setSortIndicator(_model->sortColumn(), _model->sortOrder());
}

std::array<IFileListView*, 2> CPanelWidget::fileListViews() const
{
	return { ui->_detailsView, ui->_flowView };
}

IFileListView& CPanelWidget::viewFor(const FileListViewMode mode) const
{
	return mode == FileListViewMode::Details ? static_cast<IFileListView&>(*ui->_detailsView) : *ui->_flowView;
}

void CPanelWidget::createNewTab()
{
	openPathInNewTab(_controller->panel(_panelPosition).currentDirPathPosix(), /*activate=*/true, *this, _activeTab);
}

void CPanelWidget::openCurrentItemInNewTab()
{
	tryOpenItemInNewTab(_selectionModel->currentIndex(), /*activate=*/true);
}

void CPanelWidget::onItemMiddleClicked(const QModelIndex& index)
{
	// Middle-click opens a background tab (browser-style): don't switch the current panel away from what it's showing.
	tryOpenItemInNewTab(index, /*activate=*/false);
}

void CPanelWidget::tryOpenItemInNewTab(const QModelIndex& index, bool activate)
{
	if (!index.isValid())
		return;

	const CFileSystemObject& row = _model->rowAt(index);
	if (!row.isDir())
		return;

	// For [..] this opens the parent folder ('..' is cleaned out of the path by QFileInfo)
	openPathInNewTab(row.fullAbsolutePath(), activate, *this, _activeTab);
}

void CPanelWidget::openPathInNewTab(const QString& path, bool activate, const CPanelWidget& source, int sourceIndex)
{
	const TabViewState viewState = source.viewStateOfTab(sourceIndex);
	const qulonglong id = _controller->addTab(_panelPosition, path, activate, source.tabIdAt(sourceIndex));
	const int index = appendTab(id, viewState);
	updateTabBarVisibility();

	if (activate)
		ui->_tabBar->setCurrentIndex(index); // Activates through onTabBarCurrentChanged()
}

void CPanelWidget::closeCurrentTab()
{
	onTabBarCloseRequested(_activeTab);
}

void CPanelWidget::duplicateCurrentTab()
{
	duplicateTab(_activeTab);
}

void CPanelWidget::duplicateCurrentTabOnOtherSide()
{
	emit duplicateTabOnOtherSideRequested(_activeTab);
}

void CPanelWidget::openCopyOfTab(const CPanelWidget& source, int index, bool activate)
{
	openPathInNewTab(_controller->tabPath(source._panelPosition, source.tabIdAt(index)), activate, source, index);
}

void CPanelWidget::closeAllTabsExceptCurrent()
{
	closeAllOtherTabs(_activeTab);
}

void CPanelWidget::reopenLastClosedTab()
{
	const QString path = _controller->takeLastClosedTabPath(_panelPosition);
	if (path.isEmpty())
		return;

	// The closed tab's own appearance went with it, so the new tab looks like the one on screen.
	openPathInNewTab(path, /*activate=*/true, *this, _activeTab);
}

void CPanelWidget::switchTabBy(const int step)
{
	const int count = (int)_tabs.size();
	if (count <= 1)
		return;
	ui->_tabBar->setCurrentIndex(((_activeTab + step) % count + count) % count);
}

void CPanelWidget::switchToTabByPosition(int position)
{
	if (position < 0 || position >= (int)_tabs.size())
		return;
	ui->_tabBar->setCurrentIndex(position);
}

void CPanelWidget::onTabBarCurrentChanged(int index)
{
	if (index < 0 || index >= (int)_tabs.size())
		return;

	saveActiveTabViewState();

	_controller->setActiveTab(_panelPosition, tabIdAt(index));
	activateTab(index);
}

void CPanelWidget::onTabBarCloseRequested(int index)
{
	if (index < 0 || index >= (int)_tabs.size())
		return;
	closeTabById(tabIdAt(index));
}

void CPanelWidget::closeTabById(qulonglong id)
{
	if (_tabs.size() <= 1)
		return;

	const int index = tabIndexById(id);
	if (index < 0)
		return;

	// activateTab() below restores the active tab's stored view state, so an active tab that stays open must store its live one first.
	// Before the erase: _activeTab still indexes that tab.
	if (index != _activeTab)
		saveActiveTabViewState();

	_controller->closeTab(_panelPosition, id);
	const qulonglong activeId = _controller->activeTabId(_panelPosition); // post-removal active tab

	// The closing tab's models are deleted only once activateTab() below has detached the view from them
	const PanelTab closing = _tabs[(size_t)index];
	_tabs.erase(_tabs.begin() + index);
	int controllerActiveIndex = 0;
	{
		const QSignalBlocker block(ui->_tabBar);
		ui->_tabBar->removeTab(index);
		// The removal shifted the positions after it, so the active tab is found by id
		controllerActiveIndex = tabIndexById(activeId);
		assert_r(controllerActiveIndex >= 0);
		ui->_tabBar->setCurrentIndex(controllerActiveIndex);
	}
	updateTabBarVisibility();
	activateTab(controllerActiveIndex);

	delete closing.selectionModel;
	delete closing.model;
}

void CPanelWidget::onTabBarTabMoved(int from, int to)
{
	if (from == to)
		return;

	// The tab bar has already moved the tab and its tab data: _tabs mirrors the move to stay position-aligned
	PanelTab movedTab = std::move(_tabs[(size_t)from]);
	_tabs.erase(_tabs.begin() + from);
	_tabs.insert(_tabs.begin() + to, std::move(movedTab));

	if (_activeTab == from)
		_activeTab = to;
	else if (from < _activeTab && to >= _activeTab)
		--_activeTab; // Shifted left into the gap
	else if (from > _activeTab && to <= _activeTab)
		++_activeTab; // Shifted right to make room

	_controller->moveTabPosition(_panelPosition, tabIdAt(to), (size_t)to);
}

void CPanelWidget::showContextMenuForTab(QPoint pos)
{
	const int index = ui->_tabBar->tabAt(pos);
	if (index < 0)
		return;

	QMenu menu;
	QAction* duplicateTabAction = menu.addAction(tr("Duplicate Tab"));
	QAction* duplicateOnOtherSideAction = menu.addAction(tr("Duplicate Tab on the Other Side"));
	QAction* copyPathAction = menu.addAction(tr("Copy Path to Clipboard"));
	QAction* closeTabAction = menu.addAction(tr("Close Tab") + QSL("\tMMB")); // The part after '\t' renders in the shortcut column (display only)
	closeTabAction->setEnabled(_tabs.size() > 1);
	QAction* closeOthersAction = menu.addAction(tr("Close All Other Tabs"));
	closeOthersAction->setEnabled(_tabs.size() > 1);

	const QAction* chosenAction = menu.exec(ui->_tabBar->mapToGlobal(pos));
	if (chosenAction == duplicateTabAction)
		duplicateTab(index);
	else if (chosenAction == duplicateOnOtherSideAction)
		emit duplicateTabOnOtherSideRequested(index);
	else if (chosenAction == copyPathAction)
		QApplication::clipboard()->setText(shellQuotedPath(_controller->tabById(_panelPosition, tabIdAt(index)).currentDirPathNative()));
	else if (chosenAction == closeTabAction)
		onTabBarCloseRequested(index);
	else if (chosenAction == closeOthersAction)
		closeAllOtherTabs(index);
}

void CPanelWidget::duplicateTab(int index)
{
	// Browser-style background tab, like middle-click: don't switch away from what's currently showing.
	openCopyOfTab(*this, index, /*activate=*/false);
}

void CPanelWidget::closeAllOtherTabs(int index)
{
	assert_and_return_r(index >= 0 && index < (int)_tabs.size(), );

	const qulonglong keepId = tabIdAt(index);
	std::vector<qulonglong> idsToClose;
	for (int i = 0; i < ui->_tabBar->count(); ++i)
	{
		const qulonglong id = tabIdAt(i);
		if (id != keepId)
			idsToClose.push_back(id);
	}

	for (const qulonglong id : idsToClose)
		closeTabById(id);
}

void CPanelWidget::updateTabBarVisibility()
{
	ui->_tabBar->setVisible(_tabs.size() > 1 || appliedTheme().panelLayout == PanelLayout::TabsOnFrame);
	ui->_tabBar->setTabsClosable(_tabs.size() > 1);
}

void CPanelWidget::updateTabText(int index)
{
	if (index >= 0 && index < ui->_tabBar->count())
		ui->_tabBar->setTabText(index, _controller->tabName(_panelPosition, tabIdAt(index)));
}

QString CPanelWidget::tabToolTipText(int index) const
{
	const CPanel& tab = _controller->tabById(_panelPosition, tabIdAt(index));
	const QString path = tab.currentDirPathNative();

	// A tab that has never been activated has no listing, so there are no stats to show until it's been visited.
	const std::optional<FolderContentsSummary> contents = tab.contentsSummary();
	if (!contents)
		return path;

	return path % '\n' % tr("%1 folders, %2 files (%3)").arg(contents->numFolders).arg(contents->numFiles).arg(fileSizeToString(contents->size));
}

qulonglong CPanelWidget::tabIdAt(int index) const
{
	return ui->_tabBar->tabData(index);
}

int CPanelWidget::tabIndexById(const qulonglong id) const
{
	for (int i = 0; i < ui->_tabBar->count(); ++i)
	{
		if (tabIdAt(i) == id)
			return i;
	}

	return -1;
}

int CPanelWidget::PanelTab::shownThumbnailSize() const
{
	if (viewMode == FileListViewMode::Details)
		return detailsThumbnailSize;
	return viewMode == FileListViewMode::Thumbnails ? thumbnailViewSize : 0;
}

CPanelWidget::PanelTab& CPanelWidget::activeTab()
{
	assert_debug_only(_activeTab >= 0 && _activeTab < (int)_tabs.size());
	return _tabs[(size_t)_activeTab];
}

bool CPanelWidget::fillFromList(FileListRefreshCause operation, const PanelContentsChange& change)
{
	const QModelIndex previousCurrentIndex = _selectionModel->currentIndex();
	const int previousCurrentRow = previousCurrentIndex.row();
	const qulonglong previousCurrentHash = _model->itemHash(previousCurrentIndex);

	const CPanel& panel = _controller->panel(_panelPosition);
	PanelTab& tab = activeTab();
	bool modelReset = true;
	{
		const QScopedValueRollback refilling{ _refillingList, true };
		// A change that is not full describes the current view's listing: the model holds it when the navigation ids match
		if (!change.full && tab.navigationId == panel.navigationId())
		{
			const IFileListView::ScrollPosition scrollPosition = _view->scrollPosition();
			_model->applyChanges(change.upserted, change.removedHashes);
			_view->restoreScrollPosition(scrollPosition);
			modelReset = false;
		}
		else
		{
			CPanel::CommittedListing listing = panel.committedListing();
			const std::optional<uint64_t> navigationId = listing.isCommitted ? std::optional{ panel.navigationId() } : std::nullopt;
			// A refresh keeps the scroll position, the cursor, the selection and an open editor; a navigation starts over
			const bool refresh = navigationId && navigationId == tab.navigationId;
			tab.navigationId = navigationId;
			if (!refresh)
				tab.cursorTargetHash = 0;

			if (refresh)
			{
				const IFileListView::ScrollPosition scrollPosition = _view->scrollPosition();
				modelReset = !_model->updateRows(std::move(listing.items));
				_view->restoreScrollPosition(scrollPosition);
			}
			else
				_model->setRows(std::move(listing.items), std::move(listing.folder));
		}

		placeCursorAfterFill(operation, modelReset, previousCurrentRow, previousCurrentHash);
	}
	recordCurrentItem(_selectionModel->currentIndex());

	return modelReset;
}

void CPanelWidget::placeCursorAfterFill(const FileListRefreshCause operation, const bool modelReset, const int previousRow, const qulonglong previousHash)
{
	if (const QModelIndex cursorTarget = takeListedCursorTarget(); cursorTarget.isValid())
	{
		moveCursorToItem(cursorTarget);
		return;
	}

	if (!modelReset)
	{
		// The cursor follows its item; when the item is gone, it stays on the item's row
		const QModelIndex currentIndex = _selectionModel->currentIndex();
		if (!currentIndex.isValid() || _model->itemHash(currentIndex) != previousHash)
			moveCursorToItem(_model->index(std::min(std::max(previousRow, 0), _model->rowCount() - 1), 0));
		return;
	}

	auto indexUnderCursor = _model->index(0, 0);

	// Stepping up is not a special case here: setPath() has already recorded the folder we came from as the current item for the folder we arrived at.
	if (operation != refreshCauseForwardNavigation || QSettings().value(KEY_INTERFACE_RESPECT_LAST_CURSOR_POS, INTERFACE_RESPECT_LAST_CURSOR_POS_DEFAULT).toBool())
	{
		const qulonglong itemHashToSetCursorTo = _controller->currentItemHashForFolder(_panelPosition, _controller->panel(_panelPosition).currentDirPathPosix());
		const QModelIndex itemIndexToSetCursorTo = _model->indexByHash(itemHashToSetCursorTo);
		if (itemIndexToSetCursorTo.isValid())
			indexUnderCursor = itemIndexToSetCursorTo;
		else
		{
			if (itemHashToSetCursorTo != 0)
				qInfo() << "Failed to find hash" << itemHashToSetCursorTo << "in" << currentDirPathNative();

			if (previousRow >= 0 && operation != refreshCauseCdUp && operation != refreshCauseForwardNavigation)
				indexUnderCursor = _model->index(std::min(previousRow, _model->rowCount() - 1), 0);
		}
	}

	moveCursorToItem(indexUnderCursor);
}

QModelIndex CPanelWidget::takeListedCursorTarget()
{
	qulonglong& targetHash = activeTab().cursorTargetHash;
	if (targetHash == 0)
		return {};

	const QModelIndex target = _model->indexByHash(targetHash);
	if (target.isValid())
		targetHash = 0;

	return target;
}

void CPanelWidget::fillFromPanel(FileListRefreshCause operation, const PanelContentsChange& change)
{
	const auto fillStart = std::chrono::steady_clock::now();

	endOldFrameHold();
	const bool modelReset = fillFromList(operation, change);
	// The refill can bring the listing the notice is over, a calculated folder size, or another tab with its own progress
	showBackgroundProgress();
	// After an update too: what the view's selection does through moves and removals is Qt's to decide
	applyCoreSelection();

	ui->_breadcrumbBar->setPath(_controller->panel(_panelPosition).currentDirPathPosix());
	fillHistory();
	updateCurrentVolumeButtonAndInfo();

	// Only a reset is sure to repaint the list
	if (modelReset)
	{
		skipThumbnailDwellUntilNextPaint();
		_view->callAfterNextPaint([&view = _view->itemView(), fillStart] {
			const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - fillStart).count();
			if (elapsedMs >= 100)
				qInfo() << "Displaying" << view.model()->rowCount() << "items took" << elapsedMs << "ms";
		});
	}
}

void CPanelWidget::endOldFrameHold()
{
	_oldFrameHoldTimer->stop();
	if (updatesEnabled())
		return;

	setUpdatesEnabled(true);
	updateFrame();
}

void CPanelWidget::showBackgroundProgress()
{
	const CPanel& panel = _controller->panel(_panelPosition);
	// Only while the list holds no listing: a refresh of a shown flattened listing counts its files too
	const std::optional<size_t> filesFound = activeTab().navigationId ? std::nullopt : panel.filesFoundByPendingFlattenedListing();
	if (filesFound)
	{
		_flattenedListingProgressNotice->showMessage(tr("Collecting files: %1 found").arg(QLocale{}.toString((qulonglong)*filesFound)),
			_view->itemView().viewport()->geometry(), CFadingNotice::Duration::UntilHidden);
	}
	else
		_flattenedListingProgressNotice->hide();

	const std::optional<std::vector<std::pair<qulonglong, uint64_t>>> dirSizes = panel.dirSizesBeingCalculated();
	_model->setProvisionalDirSizes(dirSizes.value_or(std::vector<std::pair<qulonglong, uint64_t>>{}));
	if (!filesFound && !dirSizes)
		_progressPollTimer->stop();
	else if (!_progressPollTimer->isActive())
		_progressPollTimer->start();
}

void CPanelWidget::showContextMenuForItems()
{
	const CPanel& panel = _controller->panel(_panelPosition);
	const bool verbRan = FileContextMenu::showForItems(panel.selectedItems(), panel.currentDirPathNative(), this, [this](const QString& folderPath) {
		_controller->setPath(_panelPosition, folderPath, refreshCauseForwardNavigation);
	});
	if (verbRan)
		_controller->refreshUnwatchedViews();
}

void CPanelWidget::calculateEachFolderSize()
{
	_controller->displayEachDirSize(_panelPosition);
	showBackgroundProgress();
}

void CPanelWidget::onSpacePressed()
{
	if (const QModelIndex itemIndex = _selectionModel->currentIndex(); itemIndex.isValid())
	{
		_controller->displayDirSize(_panelPosition, _model->itemHash(itemIndex));
		showBackgroundProgress();
	}
	invertCurrentItemSelection();
}

void CPanelWidget::invertCurrentItemSelection()
{
	const QAbstractItemModel * model = _selectionModel->model();
	QModelIndex item = _selectionModel->currentIndex();
	QModelIndex next = model->index(item.row() + 1, 0);
	if (item.isValid())
		_selectionModel->select(item, QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
	if (next.isValid())
		moveCursorToItem(next);
}

void CPanelWidget::selectionChanged(const QItemSelection& selected, const QItemSelection& deselected)
{
	if (_applyingCoreSelection)
		return;

	// This doesn't let the user select the [..] item
	for (const QItemSelectionRange& range : selected)
	{
		for (int row = range.top(); row <= range.bottom(); ++row)
		{
			if (_model->rowAt(row).isCdUp())
			{
				_selectionModel->select(_model->index(row, 0), QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
				break;
			}
		}
	}

	const auto itemHashes = [this](const QItemSelection& selection) {
		std::vector<qulonglong> hashes;
		for (const QItemSelectionRange& range : selection)
		{
			for (int row = range.top(); row <= range.bottom(); ++row)
				hashes.push_back(_model->rowAt(row).hash());
		}
		return hashes;
	};

	CPanel& panel = _controller->panel(_panelPosition);
	panel.setItemsSelected(itemHashes(deselected), false);
	panel.setItemsSelected(itemHashes(selected), true);
	updateInfoLabel();
}

void CPanelWidget::applyCoreSelection()
{
	std::vector<int> rows = _model->rowsOf(_controller->panel(_panelPosition).selectedItemHashes());
	std::erase(rows, -1);

	// Runs of adjacent rows as single ranges: a large selection is usually a few runs
	std::ranges::sort(rows);
	QItemSelection selection;
	for (size_t runBegin = 0, numRows = rows.size(); runBegin < numRows;)
	{
		size_t runEnd = runBegin + 1;
		while (runEnd < numRows && rows[runEnd] == rows[runEnd - 1] + 1)
			++runEnd;

		selection.select(_model->index(rows[runBegin], 0), _model->index(rows[runEnd - 1], 0));
		runBegin = runEnd;
	}

	{
		const QScopedValueRollback guard{ _applyingCoreSelection, true };
		CTimeElapsed timer{ true };
		_selectionModel->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
		if (const auto elapsedMs = timer.elapsed(); elapsedMs >= 100)
			qInfo() << "_selectionModel->select took" << elapsedMs << "ms for" << rows.size() << "items";
	}

	updateInfoLabel();
}

void CPanelWidget::currentItemChanged(const QModelIndex& current, const QModelIndex& /*previous*/)
{
	if (_refillingList)
		return;

	// Any cursor move other than a refill's overrides the target
	activeTab().cursorTargetHash = 0;
	recordCurrentItem(current);
}

void CPanelWidget::recordCurrentItem(const QModelIndex& current)
{
	// An invalid index means the view has no contents to put the cursor on, not that the user moved it off every item.
	// Recording it would erase the folder's remembered current item, including the one a pending navigation just set.
	if (!current.isValid())
		return;

	const qulonglong hash = _model->itemHash(current);
	_controller->setCurrentItemHashForCurrentFolder(_panelPosition, hash, false);

	// Every refill re-places the cursor, usually on the same item
	const qulonglong viewedItemHash = _model->rowAt(current.row()).isCdUp() ? _controller->panel(_panelPosition).currentDirObject().hash() : hash;
	if (viewedItemHash == _lastSignalledViewedItemHash)
		return;

	_lastSignalledViewedItemHash = viewedItemHash;
	emit currentItemChangedSignal(_panelPosition, hash);
}

void CPanelWidget::onCurrentItemChanged(Panel p, qulonglong tabId, const QString& folder, qulonglong currentItemHash)
{
	if (!displaysTab(p, tabId))
		return;

	if (_view->editingInProgress())
		return; // Can't move cursor while editing is in progress, it crashes inside Qt

	// Queued, so the tab may have navigated away from the folder this item belongs to
	if (_controller->panel(_panelPosition).currentDirObject().fullAbsolutePath() != folder)
		return;

	// The item is often not listed yet: fillFromList() then places the cursor once it is
	activeTab().cursorTargetHash = currentItemHash;
	if (const QModelIndex cursorTarget = takeListedCursorTarget(); cursorTarget.isValid())
		moveCursorToItem(cursorTarget);
}

void CPanelWidget::renameItem(const qulonglong hash, const QString& newName)
{
	const CFileSystemObject item = _controller->itemByHash(_panelPosition, hash);
	if (!item.isValid() || item.isCdUp())
		return;

	auto* mainWindow = CMainWindow::get();
	assert_and_return_r(mainWindow, );
	mainWindow->releaseFilesWithin({ item.fullAbsolutePath() });

	auto result = _controller->renameItem(_panelPosition, hash, newName, InlineRenameReplacement::Ask);
	if (result.status == InlineRenameStatus::ReplacementRequired)
	{
		// Fix for https://github.com/VioletGiraffe/file-commander/issues/123
		const UserMessage question = inlineRenameReplacementQuestion(result, newName);
		if (QMessageBox::question(this, question.title, question.text, QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes)
			return;

		result = _controller->renameItem(_panelPosition, hash, newName, InlineRenameReplacement::Replace);
	}

	if (const auto message = inlineRenameMessage(result, item.fullName().toString(), newName))
		showUserMessage(this, *message);
}

void CPanelWidget::toRoot()
{
	if (const auto currentVolume = _controller->currentVolumeInfo(_panelPosition))
		_controller->setPath(_panelPosition, currentVolume->rootObjectInfo.fullAbsolutePath(), refreshCauseOther);
}

void CPanelWidget::showFavoriteLocationsPopup(const QPoint globalPos)
{
	// Toggles: a popup that exists, shown or already closed and awaiting deletion, is closed and none opens
	if (_favoritesPopup)
	{
		_favoritesPopup->close();
		return;
	}

	const QString currentFolder = _controller->panel(_panelPosition).currentDirPathPosix();
	const auto goTo = [this](const QString& path, const bool inOtherPanel) {
		_controller->setPath(inOtherPanel ? CController::otherPanelPosition(_panelPosition) : _panelPosition, path, refreshCauseOther);
		setFocusToFileList(); // #84
	};
	const auto manage = [this, currentFolder] { CFavoriteLocationsEditor(this, currentFolder).exec(); };

	_favoritesPopup = new CFavoriteLocationsPopup(_controller->favoriteLocations(), currentFolder, goTo, manage, this);
	_favoritesPopup->popUp(globalPos);
}

void CPanelWidget::fileListViewKeyPressed(const QString& /*keyText*/, int key, Qt::KeyboardModifiers /*modifiers*/)
{
	if (key == Qt::Key_Backspace)
	{
		// Navigating back
		_controller->navigateUp(_panelPosition);
	}
}

void CPanelWidget::showFilterEditor()
{
	_filterDialog->showForEditing();
	filterTextEdited(_filterDialog->text());
}

void CPanelWidget::filterTextEdited(const QString& filterText)
{
	// The core deselects what the filter hides; the view follows when the selection is copied from the core
	CPanel& panel = _controller->panel(_panelPosition);
	panel.setNameFilter(filterText);
	_model->setNameFilter(filterText);
	applyCoreSelection();

	// Hiding the cursor's row drops the view's cursor, but not the core's current item: the cursor returns once the item shows again
	if (!_selectionModel->currentIndex().isValid())
	{
		if (const QModelIndex current = _model->indexByHash(panel.currentItem().hash()); current.isValid())
			moveCursorToItem(current);
	}
}

void CPanelWidget::filterTextConfirmed(const QString& filterText)
{
	filterTextEdited(filterText);
	_view->itemView().setFocus();
}

void CPanelWidget::copySelectionToClipboard()
{
	putSelectionOnClipboard(false);
}

void CPanelWidget::cutSelectionToClipboard()
{
	putSelectionOnClipboard(true);
}

void CPanelWidget::putSelectionOnClipboard(bool cut)
{
	const std::vector<CFileSystemObject> items = withoutItemsCoveredByOthers(_controller->panel(_panelPosition).selectedItemsOrCurrentItem(), FolderLinks::NotFollowed);
	if (items.empty())
		return; // Leaves the clipboard as it was

	if (!putFilesOnClipboard(items, cut))
	{
		showUserMessage(this, { MessageSeverity::Error, cut ? tr("Failed to cut the selection") : tr("Failed to copy the selection"),
			tr("The selected items could not be put on the clipboard. Another program may be using it.") });
	}
}

// Empty when the menu was dismissed
static std::optional<ClipboardFileFormat> chooseClipboardFileFormat(const std::vector<ClipboardFileFormat>& formats, QAbstractItemView& view)
{
	QMenu menu{ &view };
	for (const ClipboardFileFormat format : formats)
	{
		QString name;
		switch (format)
		{
		case ClipboardFileFormat::Png:       name = QCoreApplication::translate("CPanelWidget", "P&NG image (.png)"); break;
		case ClipboardFileFormat::Jpeg:      name = QCoreApplication::translate("CPanelWidget", "&JPEG image (.jpg)"); break;
		case ClipboardFileFormat::Markdown:  name = QCoreApplication::translate("CPanelWidget", "&Markdown (.md)"); break;
		case ClipboardFileFormat::Html:      name = QCoreApplication::translate("CPanelWidget", "&HTML (.html)"); break;
		case ClipboardFileFormat::PlainText: name = QCoreApplication::translate("CPanelWidget", "&Plain text (.txt)"); break;
		}
		menu.addAction(name)->setData(static_cast<int>(format));
	}
	menu.setActiveAction(menu.actions().front());

	// Paste comes from the keyboard: the menu opens at the cursor's row, not at the mouse pointer
	const QRect itemRect = view.visualRect(view.currentIndex()).intersected(view.viewport()->rect());
	const QPoint position = itemRect.isEmpty() ? view.viewport()->rect().topLeft() : itemRect.bottomLeft();
	const QAction* chosenAction = menu.exec(view.viewport()->mapToGlobal(position));
	if (!chosenAction)
		return {};

	return static_cast<ClipboardFileFormat>(chosenAction->data().toInt());
}

void CPanelWidget::pasteSelectionFromClipboard(bool specialPaste)
{
	const QMimeData* clipboardData = QApplication::clipboard()->mimeData();
	if (!clipboardData)
		return;

	if (const std::vector<ClipboardFileFormat> formats = clipboardFileFormats(*clipboardData, specialPaste); !formats.empty())
	{
		ClipboardFileFormat format = formats.front();
		if (formats.size() > 1)
		{
			const auto chosenFormat = chooseClipboardFileFormat(formats, _view->itemView());
			if (!chosenFormat)
				return;

			// The menu's event loop lets the clipboard change
			clipboardData = QApplication::clipboard()->mimeData();
			if (!clipboardData)
				return;

			const std::vector<ClipboardFileFormat> currentFormats = clipboardFileFormats(*clipboardData, specialPaste);
			if (std::find(currentFormats.cbegin(), currentFormats.cend(), *chosenFormat) == currentFormats.cend())
				return;

			format = *chosenFormat;
		}

		if (const auto message = saveClipboardAsNewFile(*clipboardData, format, currentDirPathNative()))
			showUserMessage(this, *message);
		else
			_controller->refreshUnwatchedViews();
		return;
	}

#ifndef _WIN32
	dropUrls(clipboardData->urls(), clipboardFilesDropAction(*clipboardData), {});
#else
	auto* hwnd = WidgetUtils::nativeOwnerWinId(this);
	_shellOperations->run([hwnd, folder = currentDirPathNative(), shellOperations = _shellOperations, controller = _controller] {
		if (!pasteFromClipboardWithShell(folder, hwnd))
			log_unconditional_r("The shell's Paste failed in " + folder.toStdString());

		// The runner outlives its operations
		QMetaObject::invokeMethod(shellOperations, [controller] { controller->refreshUnwatchedViews(); }, Qt::QueuedConnection);
	});
#endif
}

void CPanelWidget::goToEnteredPath(const QString& path)
{
	_view->itemView().setFocus();
	if (const auto message = _controller->goToTypedPath(_panelPosition, path))
		showUserMessage(this, *message);
}

void CPanelWidget::fillHistory()
{
	const std::vector<QString> folders = _controller->recentFolders(_panelPosition);
	if (folders.empty())
		return;

	QStringList items;
	items.reserve((qsizetype)folders.size());
	for (const QString& folder : folders)
		items.push_back(toNativeSeparators(withTrailingSeparator(folder)));

	// The active tab's current directory might not be in the list yet (e.g. a deferred save hasn't
	// caught up) -- prepend it so it's still shown/highlighted correctly instead of defaulting to some
	// unrelated entry.
	const QString currentDir = _controller->panel(_panelPosition).currentDirPathPosix();
	const QString currentDirDisplay = toNativeSeparators(withTrailingSeparator(currentDir));
	qsizetype currentDirRow = items.indexOf(currentDirDisplay);
	if (currentDirRow < 0)
	{
		items.push_front(currentDirDisplay);
		currentDirRow = 0;
	}

	ui->_breadcrumbBar->setHistory(items, (int)currentDirRow);
}

void CPanelWidget::fillFolderMenu(QMenu* menu, const QString& folderPath)
{
	static constexpr size_t maxVisitedItems = 25, maxSubfolderItems = 20;

	const auto addFolderItem = [this, menu](const QString& text, const QString& path) {
		QAction* const action = menu->addAction(text);
		assert_r(connect(action, &QAction::triggered, this, [this, path] {
			_view->itemView().setFocus();
			_controller->setPath(_panelPosition, path, refreshCauseOther);
		}));
	};

	// The subfolders on the way to visited folders, in the order of the path editor's history
	ankerl::unordered_dense::set<QString, QStringHash, std::equal_to<>> seen;
	for (const QString& visited : _controller->recentFolders(_panelPosition))
	{
		if (seen.size() >= maxVisitedItems)
			break;

		const QString path = withTrailingSeparator(visited);
		if (path.size() <= folderPath.size() || !path.startsWith(folderPath))
			continue;

		const qsizetype nameEnd = path.indexOf('/', folderPath.size()); // found: the path ends with '/'
		if (QString subfolderPath = path.left(nameEnd + 1); seen.insert(subfolderPath).second)
			addFolderItem(path.sliced(folderPath.size(), nameEnd - folderPath.size()), subfolderPath);
	}

	// Listed on the UI thread: an ancestor of a folder just listed is unlikely to stall
	const auto entries = listDirectoryWithDetails(folderPath);
	if (!entries)
		return;

	// A subfolder the visited section already has is left out
	const bool showHiddenFiles = _controller->showHiddenFiles();
	std::vector<QString> subfolderNames;
	for (const auto& entry : *entries)
	{
		const FileSystemEntryView item{ folderPath, entry };
		if (item.isDir() && (showHiddenFiles || !item.isHidden()) && !seen.contains(item.fullAbsolutePath()))
			subfolderNames.push_back(item.fullName());
	}

	if (subfolderNames.empty())
		return;

	const size_t shownCount = std::min(subfolderNames.size(), maxSubfolderItems);
	std::ranges::partial_sort(subfolderNames, subfolderNames.begin() + (ptrdiff_t)shownCount, NaturalSort::lessCaseInsensitive);

	if (!menu->isEmpty())
		menu->addSeparator();
	for (size_t i = 0; i < shownCount; ++i)
		addFolderItem(subfolderNames[i], folderPath + subfolderNames[i]);

	if (subfolderNames.size() > shownCount)
		menu->addAction(tr("... %1 more").arg(subfolderNames.size() - shownCount))->setEnabled(false);
}

void CPanelWidget::updateInfoLabel()
{
	const CPanel& panel = _controller->panel(_panelPosition);
	const FolderContentsSummary& total = _model->contentsSummary();
	const FolderContentsSummary selected = panel.selectionSummary();

	// Coloured values make the summary rich text, with the translated words escaped
	const QColor valueColor = appliedTheme().summaryValueColor;
	const bool richText = valueColor.isValid();
	const auto words = [richText](const QString& s) { return richText ? s.toHtmlEscaped() : s; };
	const auto value = [&](const QString& s) { return richText ? QStringLiteral("<span style=\"color: %1\">%2</span>").arg(valueColor.name(), s) : s; };

	QString text = words(tr("%1/%2 files, %3/%4 folders selected (%5 / %6)")).arg(
		value(QString::number(selected.numFiles)), value(QString::number(total.numFiles)),
		value(QString::number(selected.numFolders)), value(QString::number(total.numFolders)),
		value(fileSizeToString(selected.size)), value(fileSizeToString(total.size)));
	if (panel.displayMode() == CPanel::SearchResultsMode)
		text.prepend(words(tr("Search results: ")));
	ui->_infoLabel->setTextFormat(richText ? Qt::RichText : Qt::PlainText);
	ui->_infoLabel->setText(text);
}

bool CPanelWidget::fileListReturnPressOrDoubleClickPerformed(const QModelIndex& item)
{
	assert_and_return_r(item.isValid(), false);
	emit itemActivated(_model->itemHash(item), this);
	return true; // Consuming the event
}

void CPanelWidget::volumesChanged(const std::vector<VolumeInfo>& drives, Panel p, bool significantChange) noexcept
{
	if (p != _panelPosition)
		return;

	if (significantChange)
		ui->_driveButtonsWidget->setVolumes(drives);

	updateCurrentVolumeButtonAndInfo();
}

void CPanelWidget::currentVolumeChanged(Panel p) noexcept
{
	if (p != _panelPosition)
		return;

	updateCurrentVolumeButtonAndInfo();
}

bool CPanelWidget::dropUrls(const QList<QUrl>& urls, Qt::DropAction action, const QString& destinationPath)
{
	if (action != Qt::CopyAction && action != Qt::MoveAction)
		return false;

	QStringList sourcePaths;
	for (const QUrl& url : urls)
	{
		if (url.isLocalFile())
			sourcePaths.push_back(url.toLocalFile());
	}

	if (sourcePaths.empty())
		return false;

	CFileSystemObject destination{ destinationPath.isEmpty() ? currentDirPathNative() : destinationPath };
	if (destination.isFile())
		destination = CFileSystemObject(destination.parentDirPath());
	assert_and_return_r(destination.exists() && destination.isDir(), false);

	auto* mainWindow = CMainWindow::get();
	assert_and_return_r(mainWindow, false);

	return mainWindow->launchFileTransfer(action == Qt::MoveAction ? TransferKind::Move : TransferKind::Copy, sourcePaths, destination.fullAbsolutePath(), TransferPrompt::AsConfigured);
}

bool CPanelWidget::eventFilter(QObject * object, QEvent * e)
{
	QAbstractItemView& view = _view->itemView();
	if (object == &view && e->type() == QEvent::ContextMenu)
	{
		showContextMenuForItems();
		return true;
	}
	else if(object == view.viewport() && e->type() == QEvent::Wheel)
	{
		const auto* wEvent = static_cast<QWheelEvent*>(e);
		if (wEvent->modifiers() == Qt::ShiftModifier)
		{
			if (wEvent->angleDelta().y() > 0)
				_controller->navigateBack(_panelPosition);
			else
				_controller->navigateForward(_panelPosition);
			return true;
		}
		else if (wEvent->modifiers() == Qt::ControlModifier)
		{
			// One step per wheel notch, which is 120. A turn the other way drops the fraction left from the last one.
			const int angle = wEvent->angleDelta().y();
			if ((angle > 0) != (_ctrlWheelAngle > 0))
				_ctrlWheelAngle = 0;
			_ctrlWheelAngle += angle;
			if (const int steps = _ctrlWheelAngle / 120; steps != 0)
			{
				_ctrlWheelAngle -= steps * 120;
				stepThumbnailSize(steps);
			}
			return true;
		}
	}
	else if (object == view.viewport() && e->type() == QEvent::ToolTip)
	{
		// Not the model's ToolTipRole: the model stays independent of the OS shell
		const auto* helpEvent = static_cast<QHelpEvent*>(e);
		const QModelIndex index = view.indexAt(helpEvent->pos());
		if (!index.isValid())
		{
			QToolTip::hideText();
			return true;
		}

		const CFileSystemObject& row = _model->rowAt(index);
		const QString toolTip = row.fullName() % "\n\n" % QString::fromStdWString(OsShell::toolTip(row.fullAbsolutePath().toStdWString()));
		QToolTip::showText(helpEvent->globalPos(), toolTip, view.viewport(), view.visualRect(index));
		return true;
	}
	else if (object == view.viewport() && e->type() == QEvent::MouseButtonPress)
	{
		const auto* mouseEvent = static_cast<QMouseEvent*>(e);
		if (mouseEvent->button() == Qt::BackButton)
		{
			_controller->navigateBack(_panelPosition);
			return true;
		}
		else if (mouseEvent->button() == Qt::ForwardButton)
		{
			_controller->navigateForward(_panelPosition);
			return true;
		}
	}
	else if (object == ui->_tabBar && e->type() == QEvent::ToolTip)
	{
		// Composed on demand: the active tab's folder changes under it
		const auto* helpEvent = static_cast<QHelpEvent*>(e);
		const int index = ui->_tabBar->tabAt(helpEvent->pos());
		if (index >= 0)
			QToolTip::showText(helpEvent->globalPos(), tabToolTipText(index), ui->_tabBar);
		else
			QToolTip::hideText();
		return true;
	}
	else if (object == ui->_tabBar && (e->type() == QEvent::Resize || e->type() == QEvent::Move))
		updateFrame();

	return QWidget::eventFilter(object, e);
}

void CPanelWidget::onPanelContentsChanged(Panel p, qulonglong tabId, FileListRefreshCause operation, const PanelContentsChange& change)
{
	if (!displaysTab(p, tabId))
		return;

	fillFromPanel(operation, change);
	updateTabText(_activeTab);
}

void CPanelWidget::onPanelContentsInvalidated(Panel p, qulonglong tabId)
{
	if (!displaysTab(p, tabId))
		return;

	// The old frame stays up briefly: a listing that arrives by then replaces it with no blank frame between them
	setUpdatesEnabled(false);
	if (!_oldFrameHoldTimer->isActive())
		_oldFrameHoldTimer->start();

	// Display only - see PanelContentsChangedListener.
	// The tab is already at the new folder: its name does not wait for the listing.
	_model->setRows({}, {});
	PanelTab& tab = activeTab();
	tab.navigationId.reset();
	tab.cursorTargetHash = 0;
	updateInfoLabel();
	updateTabText(_activeTab);

	// The notice of a view this one replaces must not show over it; a new one appears after the timer's interval
	_flattenedListingProgressNotice->hide();
	if (_controller->panel(_panelPosition).filesFoundByPendingFlattenedListing())
		_progressPollTimer->start();
}

// Only the tab on screen can repaint; switching to another re-attaches the shared view, which refetches every row.
void CPanelWidget::onIconsChanged(const std::vector<qulonglong>& objectHashes)
{
	if (_model)
		_model->onIconsChanged(objectHashes);
}

void CPanelWidget::onAllIconsChanged()
{
	if (_model)
		_model->onAllIconsChanged();
}

// Every tab of this side notifies us, but only one of them is on screen.
bool CPanelWidget::displaysTab(Panel p, qulonglong tabId) const
{
	return p == _panelPosition && tabId == tabIdAt(_activeTab);
}

CFileListInteraction& CPanelWidget::fileListInteraction()
{
	return _fileListInteraction;
}

void CPanelWidget::moveCursorToItem(const QModelIndex& index)
{
	_fileListInteraction.moveCursorToItem(_view->itemView(), index);
}

QAbstractItemModel * CPanelWidget::model() const
{
	return _model;
}

qulonglong CPanelWidget::currentItemHash() const
{
	return _model->itemHash(_selectionModel->currentIndex());
}

void CPanelWidget::invertSelection()
{
	_controller->panel(_panelPosition).invertSelection();
	applyCoreSelection();
}

void CPanelWidget::setItemsSelectedByPattern(const QString& patternText, const bool selected, const bool filesOnly)
{
	_controller->panel(_panelPosition).setItemsSelectedByPattern(patternText, selected, filesOnly);
	applyCoreSelection();
}

void CPanelWidget::selectFilesWithExtensionOfCurrentItem()
{
	_controller->panel(_panelPosition).selectFilesWithExtensionOf(currentItemHash());
	applyCoreSelection();
}

void CPanelWidget::moveCursorToFirstFile()
{
	const int row = _model->firstFileRow();
	if (row >= 0)
		moveCursorToItem(_model->index(row, 0));
}

void CPanelWidget::sortBy(const FileListSortField field)
{
	const int column = columnOf(field);
	const Qt::SortOrder order = _model->sortColumn() == column && _model->sortOrder() == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder;
	_model->sort(column, order);
	if (viewMode() == FileListViewMode::Details)
		showSortIndicatorOfModel();
}

void CPanelWidget::copySelectedItemsPathsToClipboard() const
{
	if (const QString pathLines = _controller->panel(_panelPosition).selectedOrCurrentItemPathLines(); !pathLines.isEmpty())
		QApplication::clipboard()->setText(pathLines);
}

void CPanelWidget::onSettingsChanged()
{
	setFileListFontFromSettings();
	ui->_detailsView->setColumnSeparatorsShown(QSettings{}.value(KEY_INTERFACE_SHOW_COLUMN_SEPARATORS, INTERFACE_SHOW_COLUMN_SEPARATORS_DEFAULT).toBool());
}

void CPanelWidget::setFileListFontFromSettings()
{
	QFont font = fileListFont();
	if (const std::optional<int> size = tabletModeFontPointSize())
		font.setPointSize(*size);
	for (IFileListView* view : fileListViews())
		setFontThroughStyleSheet(view->itemView(), font);
}

void CPanelWidget::applyTheme()
{
	const Theme& theme = appliedTheme();
	const bool flat = theme.structure == ThemeStructure::Flat;
	assert_r(flat == (theme.panelLayout != PanelLayout::Stacked));

	arrangeRows(theme.panelLayout);
	// PathInFrame: the path field centred and as wide as its text
	for (QSpacerItem* spacer : { ui->pathRowLeftSpacer, ui->pathRowRightSpacer })
		spacer->changeSize(0, 0, theme.panelLayout == PanelLayout::PathInFrame ? QSizePolicy::Expanding : QSizePolicy::Fixed, QSizePolicy::Minimum);
	ui->pathRowLayout->invalidate();
	ui->_breadcrumbBar->applyTheme();
	updateTabBarVisibility();

	// The file list has no padding: its rows reach the panel's border. The stylesheet pads the info label.
	// The margins are the border's width. A flat panel's top edge is behind its first row.
	const int padding = theme.metrics.panelPadding;
	const int border = flat ? flatFrameWidth(theme) : theme.metrics.panelBorderWidth;
	ui->verticalLayout->setContentsMargins(border, flat ? 0 : border, border, border);
	ui->verticalLayout->setSpacing(theme.metrics.panelRowSpacing);
	ui->driveRowLayout->setContentsMargins(padding, flat ? 0 : padding, padding, 0);
	ui->_driveButtonsWidget->setButtonSpacing(theme.metrics.driveButtonSpacing);
	ui->_tabBar->setSpacing(theme.metrics.tabSpacing);
	ui->pathRowLayout->setContentsMargins(padding, 0, padding, 0);
	ui->tabRowLayout->setContentsMargins(padding, 0, padding, 0);

	FileListLook look = theme.fileList;
	look.cursorGlowRadius = theme.metrics.glowRadius;
	for (IFileListView* view : fileListViews())
		view->setLook(look);
	updateFrame();
	// The summary's values take the theme's colour. _model is null until initPanel() shows a tab.
	if (_model)
		updateInfoLabel();
}

void CPanelWidget::updateFrame()
{
	// endOldFrameHold() calls this again: an ancestor paints the glow, and its repaint would erase a panel that is not painting
	if (!updatesEnabled())
		return;

	update();
	_frameGlow->refresh();
}

void CPanelWidget::arrangeRows(const PanelLayout layout)
{
	QBoxLayout& rows = *ui->verticalLayout;
	QLayoutItem* const drives = ui->driveRowLayout, * const path = ui->pathRowLayout, * const tabs = ui->tabRowLayout;
	QLayoutItem* const list = rows.itemAt(rows.indexOf(ui->_viewStack)), * const info = rows.itemAt(rows.indexOf(ui->_infoLabel));
	assert_and_return_r(list && info, );

	using Order = std::array<QLayoutItem*, 5>;
	const Order order = layout == PanelLayout::Stacked ? Order{ drives, path, tabs, list, info }
		: layout == PanelLayout::PathInFrame ? Order{ path, drives, tabs, list, info }
		: Order{ tabs, path, list, drives, info };

	for (int i = 0; i < (int)order.size(); ++i)
	{
		QLayoutItem* const item = order[(size_t)i];
		if (rows.itemAt(i) == item)
			continue;

		rows.removeItem(item);
		// A child layout must go back through insertLayout(): removing it took it from this layout's children
		if (QLayout* const childLayout = item->layout())
			rows.insertLayout(i, childLayout);
		else
			rows.insertItem(i, item);
	}
}

CPanelWidget::FlatFrame CPanelWidget::flatFrame() const
{
	const Theme& theme = appliedTheme();
	FlatFrame frame;

	int top = 0;
	if (theme.panelLayout == PanelLayout::PathInFrame)
		top = ui->_breadcrumbBar->geometry().center().y(); // the path row's widgets cover the part of the edge behind them
	else if (const int current = ui->_tabBar->currentIndex(); ui->_tabBar->isVisibleTo(this) && current >= 0)
	{
		const QRect strip = ui->_tabBar->geometry();
		top = strip.bottom();
		const QRect tab = ui->_tabBar->tabRect(current).translated(strip.topLeft());
		(tab.bottom() == strip.bottom() ? frame.openTab : frame.closedTab) = tab;
	}

	frame.outerLine = QRect{ QPoint{ 0, top }, QPoint{ width() - 1, height() - 1 } };
	return frame;
}

QPainterPath CPanelWidget::outlineOf(const FlatFrame& frame)
{
	QPainterPath outline;
	outline.addPolygon(frameLine(frame.outerLine, frame.openTab, 0));
	outline.closeSubpath();
	if (frame.closedTab)
		outline.addRect(QRectF{ *frame.closedTab });
	return outline;
}

std::optional<CGlowUnderlay::Glow> CPanelWidget::frameGlow() const
{
	const Theme& theme = appliedTheme();
	if (theme.structure != ThemeStructure::Flat || theme.metrics.glowRadius <= 0 || !property(activePanelProperty).toBool())
		return {};

	return CGlowUnderlay::Glow{ .shape = outlineOf(flatFrame()), .color = theme.palette.accent, .radius = theme.metrics.glowRadius };
}

void CPanelWidget::updateCurrentVolumeButtonAndInfo()
{
	const auto currentVolumeInfo = _controller->currentVolumeInfo(_panelPosition);
	ui->_driveButtonsWidget->setCurrentVolume(currentVolumeInfo ? std::optional{ currentVolumeInfo->id() } : std::nullopt);
	if (currentVolumeInfo)
	{
		const uint64_t volumeSize = currentVolumeInfo->volumeSize, freeSize = currentVolumeInfo->freeSize;
		ui->_driveInfoLabel->setText(tr("%1 (%2 free)").arg(volumeSizeText(volumeSize), volumeSizeText(freeSize)));
		ui->_driveInfoLabel->setToolTip(volumeToolTip(*currentVolumeInfo));

		ui->_driveUsageBar->setSpace(volumeSize, freeSize);
		ui->_driveUsageBar->setToolTip(volumeUsageText(*currentVolumeInfo));
		ui->_driveUsageBar->setVisible(volumeSize > 0);
	}
	else
	{
		ui->_driveInfoLabel->clear();
		ui->_driveInfoLabel->setToolTip({});
		ui->_driveUsageBar->hide();
	}
}
