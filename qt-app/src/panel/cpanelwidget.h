#pragma once

#include "filelistwidget/cfiledetailsview.h"
#include "filelistwidget/cfilelistinteraction.h"
#include "filelistwidget/ifilelistview.h"
#include "iconprovider/ciconprovider.h"
#include "tabviewstates.h"

#include "ccontroller.h"
#include "filelist/filelistsorter.h"


// Submodule includes
#include "hash/hash_functors.hpp"
#include "widgets/cglowunderlay.h"


DISABLE_COMPILER_WARNINGS
#include <3rdparty/ankerl/unordered_dense.h>

#include <QItemSelection>
#include <QPainterPath>
#include <QPointer>
#include <QRect>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <array>
#include <chrono>
#include <deque>
#include <memory>
#include <optional>
#include <stdint.h>

namespace Ui {
class CPanelWidget;
}

class CFadingNotice;
class QItemSelectionModel;
class QMenu;
class QStandardItem;
class QTimer;
class QUrl;

class CFileListModel;
class CFileListFilterDialog;
class CFavoriteLocationsPopup;
class CShellOperationRunner;
class CThumbnailProvider;
enum class PanelLayout; // themes/theme.h


class CPanelWidget final : public QWidget,
					 private CController::IVolumeListObserver,
					 public PanelContentsChangedListener,
					 private FileListReturnPressOrDoubleClickObserver,
					 public CurrentItemChangedListener,
					 public IconsChangedListener
{
	Q_OBJECT

public:
	explicit CPanelWidget(QWidget *parent = nullptr) noexcept;
	~CPanelWidget() noexcept  override;

	void init(CController* controller, CShellOperationRunner& shellOperations, CIconProvider& iconProvider, CThumbnailProvider& thumbnailProvider);

	void setFocusToFileList(Qt::FocusReason reason = Qt::OtherFocusReason);
	void focusPathNavigatorWithPathSelected();
	// The active panel has an accent border; see also IFileListView::setShownAsActivePanel()
	void setShownAsActivePanel(bool active);

	// Persists every tab's view, column layout and thumbnail sizes. Called at shutdown: nothing else writes this store.
	void saveTabViewStates() const;

	// The active tab's
	[[nodiscard]] FileListViewMode viewMode() const;
	void setViewMode(FileListViewMode mode);

	// The thumbnail sizes offered, in logical pixels, smallest first
	static constexpr std::array<int, 5> thumbnailSizes{ 64, 96, 128, 192, 256 };
	// The active tab's, in its view; 0 while the details or the brief view shows icons
	[[nodiscard]] int thumbnailSize() const;
	// Requires a size from thumbnailSizes, or 0 in the details view. Not in the brief view.
	void setThumbnailSize(int size);

	[[nodiscard]] QString currentDirPathNative() const;

	[[nodiscard]] Panel panelPosition() const;
	void initPanel(Panel p);

	// Tabs (this side). The tab bar and the per-tab models (_tabs) are kept position-aligned with each
	// other; CController's tabs are addressed by tab ID, recovered from a tab bar position via tabIdAt().
	void createNewTab();          // New tab showing the current folder, switched to
	void closeCurrentTab();       // Closes the active tab (no-op when it's the only one)
	void switchTabBy(int step);   // +1: the next tab, -1: the previous one, wrapping around
	void openCurrentItemInNewTab(); // Ctrl+Up: opens the folder under the cursor in a new tab (no-op if it's not a folder)
	void reopenLastClosedTab();   // Reopens this side's most recently closed tab as a new tab at the end (path only, history is not preserved)
	void duplicateCurrentTab();   // Opens a background tab with the same path (menu counterpart of the tab context menu's "Duplicate Tab")
	void duplicateCurrentTabOnOtherSide(); // Emits duplicateTabOnOtherSideRequested()
	// Opens a new tab at the end with the path and the look of tab 'index' of source, which may be the other side's widget
	void openCopyOfTab(const CPanelWidget& source, int index, bool activate);
	void closeAllTabsExceptCurrent();

	// CPanel observers
	void onPanelContentsChanged(Panel p, qulonglong tabId, FileListRefreshCause operation, const PanelContentsChange& change) override;
	void onPanelContentsInvalidated(Panel p, qulonglong tabId) override;
	void onIconsChanged(const std::vector<qulonglong>& objectHashes) override;
	void onAllIconsChanged() override;

	[[nodiscard]] CFileListInteraction& fileListInteraction();
	[[nodiscard]] QAbstractItemModel* model() const;

// Selection: the active tab's CPanel owns it, the view shows a copy
	// Copies the selection from the core into the view
	void applyCoreSelection();
	[[nodiscard]] qulonglong currentItemHash() const;
	void invertSelection();
	void setItemsSelectedByPattern(const QString& patternText, bool selected, bool filesOnly);
	void selectFilesWithExtensionOfCurrentItem();
	void moveCursorToFirstFile(); // Scrolls past the folders (they always sort on top) and puts the cursor on the first file
	void sortBy(FileListSortField field); // The same field again reverses the order
	void calculateEachFolderSize(); // Each row shows its running total until its folder's size is calculated
	void toRoot();
	void copySelectedItemsPathsToClipboard() const; // Paths of all the selected items, or of the item under cursor if there's no selection

	void onSettingsChanged();
	// The user's font, at the tablet mode size in tablet mode
	void setFileListFontFromSettings();

	void showFilterEditor();

signals:
	void itemActivated(qulonglong hash, CPanelWidget * panel);
	void currentItemChangedSignal(Panel p, qulonglong itemHash);
	// model() returns the newly active tab's model from here on
	void activeTabChanged();
	void duplicateTabOnOtherSideRequested(int index);

protected:
	bool eventFilter(QObject * object , QEvent * e) override;
	// Draws the frame of a flat panel, and in TabsOnFrame the inside of the frame and the line above the drives
	void paintEvent(QPaintEvent* event) override;

private slots:
	void showContextMenuForItems();
	void showContextMenuForTab(QPoint pos);
	void onSpacePressed();
	void invertCurrentItemSelection();
	void selectionChanged(const QItemSelection& selected, const QItemSelection& deselected);
	void currentItemChanged(const QModelIndex& current, const QModelIndex& previous);
	void renameItem(qulonglong hash, const QString& newName);
	void showFavoriteLocationsPopup(QPoint globalPos);
	void fileListViewKeyPressed(const QString& keyText, int key, Qt::KeyboardModifiers modifiers);
	void filterTextEdited(const QString& filterText);
	void filterTextConfirmed(const QString& filterText);
	void copySelectionToClipboard();
	void cutSelectionToClipboard();
	void pasteSelectionFromClipboard(bool specialPaste = false);
	void goToEnteredPath(const QString& path);
	void onItemMiddleClicked(const QModelIndex& index); // Middle-click: opens the folder in a new tab (no-op if it's not a folder)

private:
	// Returns true if it reset the model
	bool fillFromList(FileListRefreshCause operation, const PanelContentsChange& change);
	// change: what onPanelContentsChanged() received; a full one, the default, refills from the panel's committed listing
	void fillFromPanel(FileListRefreshCause operation, const PanelContentsChange& change = {});
	// Repaints the panel if onPanelContentsInvalidated() stopped its painting
	void endOldFrameHold();
	// Shows the files a pending flattened listing has found over the empty list, and the running sizes of folders in their Size cells.
	// Keeps _progressPollTimer running while either is in progress, and stops it once neither is.
	void showBackgroundProgress();
	// The core's cursor target once listed; after a refresh, the cursor's item, or its row when the item is gone; after a navigation, the item
	// remembered for the folder. previousRow: the cursor's row before the refill, -1 for none.
	void placeCursorAfterFill(FileListRefreshCause operation, bool modelReset, int previousRow, qulonglong previousHash);
	// The active tab's cursor target once the model lists it, consuming the target; invalid until then
	[[nodiscard]] QModelIndex takeListedCursorTarget();
	// Preserves the item's selection state
	void moveCursorToItem(const QModelIndex& index);
	[[nodiscard]] std::array<IFileListView*, 2> fileListViews() const;
	[[nodiscard]] IFileListView& viewFor(FileListViewMode mode) const;
	// Stores the cursor's item in the core and signals a change of it
	void recordCurrentItem(const QModelIndex& current);
	void fillHistory();
	// folderPath's subfolders on the way to visited folders, at most 50, then up to 30 of its other subfolders
	void fillFolderMenu(QMenu* menu, const QString& folderPath);
	void updateInfoLabel();

// Callbacks
	bool fileListReturnPressOrDoubleClickPerformed(const QModelIndex& item) override;
	void volumesChanged(const std::vector<VolumeInfo>& drives, Panel p, bool significantChange) noexcept override;
	void currentVolumeChanged(Panel p) noexcept override;
	void onCurrentItemChanged(Panel p, qulonglong tabId, const QString& folder, qulonglong currentItemHash) override;

// Internal methods
	// Copies or moves the local files among urls; an empty destinationPath means the current folder
	bool dropUrls(const QList<QUrl>& urls, Qt::DropAction action, const QString& destinationPath);
	// The selected items, or the item under the cursor; cut: a paste moves them instead of copying
	void putSelectionOnClipboard(bool cut);

	// The checked drive button, and the current volume's label and usage bar
	void updateCurrentVolumeButtonAndInfo();
	// Sets the geometry and the file list's shape from the theme in effect
	void applyTheme();
	// Puts the rows in the layout's order
	void arrangeRows(PanelLayout layout);

	// Where a flat panel's frame runs
	struct FlatFrame {
		QRect outerLine;
		// TabsOnFrame: the current tab, in this widget's coordinates. Open into the frame on the strip's last row, closed on another.
		std::optional<QRect> openTab, closedTab;
	};
	[[nodiscard]] FlatFrame flatFrame() const;
	// Along the frame's outer lines and around the current tab
	[[nodiscard]] static QPainterPath outlineOf(const FlatFrame& frame);
	// The glow around the active flat panel's outline. An ancestor paints it, so the panel needs no margin for it.
	[[nodiscard]] std::optional<CGlowUnderlay::Glow> frameGlow() const;
	// Repaints the flat frame and its glow
	void updateFrame();

// Tab helpers (UI side; _tabs is position-aligned with the tab bar; CController is addressed by tab ID, see tabIdAt())
	struct PanelTab {
		CFileListModel* model = nullptr;
		QItemSelectionModel* selectionModel = nullptr;
		FileListViewMode viewMode = FileListViewMode::Details;
		int detailsThumbnailSize = 0, thumbnailViewSize = 0;
		CFileDetailsView::ColumnLayout columnLayout; // Saved while the tab is in the background or in the flow view
		std::optional<uint64_t> navigationId; // CPanel::navigationId() of the listing in the model; empty while it holds none
		qulonglong cursorTargetHash = 0; // The item the core designated for the cursor, kept until a listing has it; 0 for none
		IFileListView::ScrollPosition scrollPosition; // Saved while the tab is in the background

		// The one of viewMode, which the model holds
		[[nodiscard]] int shownThumbnailSize() const;
	};
	// Adds core tab tabId at the end of the tab bar, with its models sorted as the core tab is, without activating it. Returns its position.
	int appendTab(qulonglong tabId, const TabViewState& viewState);
	[[nodiscard]] TabViewState viewStateOfTab(int index) const; // What tab 'index' looks like right now
	[[nodiscard]] qulonglong tabIdAt(int index) const; // The tab ID stored as this tab bar position's tab data
	[[nodiscard]] int tabIndexById(qulonglong id) const; // The tab bar position holding id; -1 for none
	// Requires a shown tab: initPanel() shows one
	[[nodiscard]] PanelTab& activeTab();
	[[nodiscard]] bool displaysTab(Panel p, qulonglong tabId) const; // Filters the per-tab CPanel notifications down to the tab on screen
	void activateTab(int index);                   // Points the tab's view at tab 'index's models, restoring its own column widths, sort, scroll position and filter box
	// Shows the active tab's models in the view of its mode, and nothing in the other view
	void showActiveTabInItsView();
	// The details view's header shows the active tab's sorting
	void showSortIndicatorOfModel();
	void saveActiveTabViewState();                 // Stores what activateTab() restores, before the view shows another tab
	void onTabBarCurrentChanged(int index);
	void onTabBarCloseRequested(int index);
	void onTabBarTabMoved(int from, int to);        // Drag-reorder: mirrors the tab bar's move into _tabs and CController
	void closeTabById(qulonglong id);       // Closes whichever tab currently holds id (re-resolves its position fresh); shared by onTabBarCloseRequested and closeAllOtherTabs
	void updateTabBarVisibility();                 // The bar stays hidden while there's only one tab, except where the tabs stand on the frame; a sole tab has no close button
	void updateTabText(int index);
	[[nodiscard]] QString tabToolTipText(int index) const; // Tab's full path + folder contents stats, composed on hover
	// activate=false keeps the new tab in the background.
	// The new tab looks like tab sourceIndex of source: this widget's active tab, except when duplicating a tab.
	void openPathInNewTab(const QString& path, bool activate, const CPanelWidget& source, int sourceIndex);
	void tryOpenItemInNewTab(const QModelIndex& index, bool activate); // Opens the item in a new tab if it's a folder ([..] opens the parent)
	void duplicateTab(int index);       // Tab context menu: opens a new tab showing the same path as tab 'index'
	void closeAllOtherTabs(int index);  // Tab context menu: closes every tab except 'index'
	void switchToTabByPosition(int position); // Ctrl+1..9: jumps to the tab at this position (no-op if it doesn't exist)

	// Ctrl+wheel: steps through thumbnailSizes, below the smallest of which the details view shows icons. Nothing in the brief view.
	void stepThumbnailSize(int steps);
	// Requests the item's thumbnail if the item is still on screen after a dwell, so that the items a scroll passes request nothing
	void requestThumbnailAfterDwell(qulonglong itemHash);
	// For a list shown anew, which no scroll passes: no dwell until the view's next paint ends. Drops the dwells in progress.
	void skipThumbnailDwellUntilNextPaint();
	// Requests the thumbnails of the items still on screen whose dwell is over
	void requestDwelledThumbnails();

private:
	CFileListInteraction            _fileListInteraction;
	IFileListView                 * _view = nullptr; // The active tab's: the details or the flow view
	CFileListFilterDialog          * _filterDialog = nullptr;
	QPointer<CFavoriteLocationsPopup> _favoritesPopup; // See showFavoriteLocationsPopup()
	Ui::CPanelWidget              * ui = nullptr;
	CController                   * _controller = nullptr;
	CShellOperationRunner         * _shellOperations = nullptr;
	CIconProvider                 * _iconProvider = nullptr;
	CThumbnailProvider            * _thumbnailProvider = nullptr;
	// The active tab's models (also held in _tabs[_activeTab]); kept as members so the rest of the widget stays tab-agnostic.
	QItemSelectionModel           * _selectionModel = nullptr;
	CFileListModel                * _model = nullptr;
	std::vector<PanelTab>           _tabs;
	int                             _activeTab = -1;
	// For [..], the current folder's hash: viewers show that folder, and the [..] items of sibling folders have the same hash
	qulonglong                      _lastSignalledViewedItemHash = 0;
	bool                            _applyingCoreSelection = false; // Stops selectionChanged() from pushing the copy back
	bool                            _refillingList = false; // Stops currentItemChanged() from taking the refill's cursor moves for the user's
	Panel                           _panelPosition = Panel::UnknownPanel;
	int                             _ctrlWheelAngle = 0; // Ctrl+wheel rotation not yet taken as a step: a touchpad sends fractions of one
	struct ThumbnailDwell {
		qulonglong itemHash;
		std::chrono::steady_clock::time_point end;
	};
	std::deque<ThumbnailDwell>      _thumbnailDwells; // In the order they end
	ankerl::unordered_dense::set<qulonglong, identity_hash> _itemsInThumbnailDwell; // By item hash
	QTimer                        * _thumbnailDwellTimer = nullptr; // One for all the dwells: a timer per item exhausts Windows' precise timers
	bool                            _thumbnailDwellSkipped = false; // See skipThumbnailDwellUntilNextPaint()
	std::unique_ptr<CGlowUnderlay>  _frameGlow;
	QTimer                        * _oldFrameHoldTimer = nullptr; // Active while the screen shows rows the model no longer holds
	QTimer                        * _progressPollTimer = nullptr; // Active while a flattened listing or a folder size calculation is in progress
	CFadingNotice                 * _flattenedListingProgressNotice = nullptr; // Owned by the view stack
};
