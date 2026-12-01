#include "ccontroller.h"

#include "settings.h"
#include "shell/cshell.h"
#include "filesystemhelperfunctions.h"
#include "filesystemhelpers/filestatistics.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "fileoperations/centrypath.h"
#include "fileoperations/entrycreation.h"
#include "fileoperations/fileoperationtexts.h"
#include "random/randomnumbergenerator.h"
#include "system/cpuinfo.hpp"
#include "threading/thread_helpers.h"


DISABLE_COMPILER_WARNINGS
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QSettings>
#include <QStringBuilder>
#include <QStringList>
#include <QThread>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <functional>
#include <mutex>
#include <optional>
#include <unordered_set>
#include <vector>

CController* CController::_instance = nullptr;

namespace {
	// One persisted tab, as stored in a single KEY_*PANEL_TABS list entry.
	struct PersistedTab {
		qulonglong id = 0; // 0 when the entry predates ids: the caller assigns a fresh one
		qulonglong cursorHash = 0;
		QString path;
		std::optional<std::pair<FileListSortField, Qt::SortOrder>> sorting; // Absent from entries that predate it
	};

	[[nodiscard]] QString encodeTabRecord(qulonglong id, qulonglong cursorHash, FileListSortField sortField, Qt::SortOrder sortOrder, const QString& path) {
		return QString::number(id) + ':' + QString::number(cursorHash) + ':' + QString::number((int)sortField) + ':' + QString::number((int)sortOrder) + ':' + path;
	}

	// The number between 'from' and the next ':' in 'record'; on success, advances 'from' past that ':'
	[[nodiscard]] std::optional<qulonglong> takeNumericField(const QString& record, qsizetype& from) {
		const qsizetype end = record.indexOf(':', from);
		if (end <= from)
			return std::nullopt;

		bool parsed = false;
		const qulonglong value = QStringView{ record }.sliced(from, end - from).toULongLong(&parsed);
		if (!parsed)
			return std::nullopt;

		from = end + 1;
		return value;
	}

	// A stored path is always absolute, so it cannot imitate a "<digits>:" field: on Windows the drive is a letter,
	// elsewhere the path starts with '/'. A record without the id and cursor fields is therefore a pre-id record,
	// and one without the two sorting fields after them predates those.
	[[nodiscard]] PersistedTab parseTabRecord(const QString& record) {
		qsizetype position = 0;
		const auto id = takeNumericField(record, position);
		const auto cursorHash = id ? takeNumericField(record, position) : std::nullopt;
		if (!cursorHash || *id == 0)
			return { .path = record };

		PersistedTab tab{ .id = *id, .cursorHash = *cursorHash };
		const qsizetype sortingStart = position;
		const auto sortField = takeNumericField(record, position);
		const auto sortOrder = sortField ? takeNumericField(record, position) : std::nullopt;
		if (sortOrder && *sortField <= (qulonglong)FileListSortField::Date && *sortOrder <= (qulonglong)Qt::DescendingOrder)
			tab.sorting.emplace((FileListSortField)*sortField, (Qt::SortOrder)*sortOrder);
		else
			position = sortingStart;

		tab.path = record.sliced(position);
		return tab;
	}

	// Random: instances sharing the settings may run at the same time, and a counter there would hand them the same ids.
	// The minimum of 1 keeps out 0, which means "no tab".
	[[nodiscard]] qulonglong newTabId() {
		return EntropySeededRNG<qulonglong, 1>::next();
	}

	inline uint32_t optimalCpuCount() {
		const auto cpu = CpuCount::get();
		uint32_t optimalCores = std::max(cpu.performanceCoreCount(), cpu.efficiencyCoreCount());
		if (optimalCores > 1 && optimalCores == cpu.logicalProcessorCount())
			optimalCores -= 1; // Leave one core free for the UI thread and other system tasks

		return optimalCores;
	}
}

CController::CController(std::function<void()> wakeUiThread) :
	_favoriteLocations{ KEY_FAVORITES, KEY_FAVORITES_LEGACY },
	_listingThreadPool{ 4, "Panel file list pool" },
	_statisticsThreadPool{ StatisticsThreadPoolWorkers, "File statistics pool" },
	_workerPool{ optimalCpuCount(), "Application pool"},
	_wakeUiThread{ std::move(wakeUiThread) }
{
	assert_r(_instance == nullptr); // Only makes sense to create one controller
	_instance = this;

	_volumeEnumerator.addObserver(this);

	_volumeEnumerator.updateSynchronously();

	// Rebuild each side's tabs from settings (migrating from the legacy single-path keys on first run).
	for (const Panel p : { Panel::LeftPanel, Panel::RightPanel })
		restorePanelState(p);

	_volumeEnumerator.startEnumeratorThread();

	_wcxHost.setWcxSearchPath(QCoreApplication::applicationDirPath());

	const auto cpu = CpuCount::get();
	qInfo().nospace().noquote() << "CPU: " << QString::fromStdString(cpuModelName()) << ", cores: " << cpu.performanceCoreCount() << "P+" << cpu.efficiencyCoreCount() << "E, " << cpu.logicalProcessorCount() << " logical, worker pool: " << _workerPool.maxWorkersCount();
}

CController::~CController()
{
	assert_r(_panels[(size_t)Panel::LeftPanel].tabs.empty());
	assert_r(_panels[(size_t)Panel::RightPanel].tabs.empty());

	_workerPool.finishAllThreads(false);

	_instance = nullptr;
}

CController& CController::get()
{
	assert_r(_instance);
	return *_instance;
}

void CController::shutdown()
{
	assert_r(QThread::currentThread() == qApp->thread());
	std::unique_lock lock(_pluginAccessMutex);
	assert_r(!_panels[(size_t)Panel::LeftPanel].tabs.empty());
	assert_r(!_panels[(size_t)Panel::RightPanel].tabs.empty());

	// Capture the final state (notably each tab's cursor position, which pure cursor moves don't otherwise persist)
	// before stopping and destroying the panels.
	// Written even when unchanged: another instance sharing the settings may have written since, and the instance closed last wins.
	for (const Panel p : { Panel::LeftPanel, Panel::RightPanel })
	{
		_lastSavedTabSignature[(size_t)p].clear();
		savePanelState(p);
	}
	saveHistory();

	// One-time cleanup of superseded keys: the cursor hashes now live inside the tab records savePanelState just wrote,
	// and tab ids are random. Removing a key that isn't there still dirties the settings, so check first - this runs on
	// every exit for the rest of time.
	QSettings supersededKeys;
	for (const QString& key : { KEY_LPANEL_TAB_CURSORS, KEY_RPANEL_TAB_CURSORS, KEY_NEXT_TAB_ID })
	{
		if (supersededKeys.contains(key))
			supersededKeys.remove(key);
	}

	_volumeEnumerator.shutdown();

	// CPanel destruction raises its abort flag before retiring the panel's tagged work, so an in-flight recursive
	// scan exits promptly. The shared pools must remain alive until every panel has completed that handshake.
	for (auto& tabList : _panels)
		tabList.tabs.clear();
	_listingThreadPool.finishAllThreads(false);
	_activePanel = Panel::UnknownPanel;

	for (auto& listeners : _panelContentsListeners)
		listeners.clear();
	for (auto& listeners : _currentItemChangedListeners)
		listeners.clear();
	_volumesChangedListeners.clear();
	// Move external callables out while access is exclusive, then destroy them after releasing the gate: capture
	// destructors are external code and must be free to re-enter the controller without deadlocking.
	std::vector<PanelContentsSubscription> retiredPanelSubscriptions;
	retiredPanelSubscriptions.swap(_panelContentsSubscriptions);

	lock.unlock();
	_uiQueue.clear();
}

void CController::subscribeToPanelContents(const CPluginProxy* subscriber, PanelContentsSubscriber callback)
{
	assert_r(QThread::currentThread() == qApp->thread());
	assert_r(std::find_if(_panelContentsSubscriptions.begin(), _panelContentsSubscriptions.end(),
		[subscriber](const auto& subscription) { return subscription.subscriber == subscriber; }) == _panelContentsSubscriptions.end());

	{
		std::shared_lock lock(_pluginAccessMutex);
		if (_panels[(size_t)Panel::LeftPanel].tabs.empty() || _panels[(size_t)Panel::RightPanel].tabs.empty())
			return; // The panels are gone, and nothing will ever be published again

		_panelContentsSubscriptions.emplace_back(PanelContentsSubscription{ subscriber, std::move(callback) });
	}

	const PanelContentsSubscriber initialDeliveryCallback = _panelContentsSubscriptions.back().callback;

	// Initial delivery is one stable batch: subscription changes made by the callback apply afterwards.
	for (const Panel p : { Panel::LeftPanel, Panel::RightPanel })
	{
		panel(p).readCommittedContents([&initialDeliveryCallback, p](const QString& folder, const FileListHashMap& contents) {
			initialDeliveryCallback(p, folder, contents);
		});
	}
}

void CController::unsubscribeFromPanelContents(const CPluginProxy* subscriber)
{
	std::erase_if(_panelContentsSubscriptions, [subscriber](const auto& subscription) { return subscription.subscriber == subscriber; });
}

void CController::publishPanelContents(Panel p)
{
	const auto subscriptions = _panelContentsSubscriptions;
	panel(p).readCommittedContents([&subscriptions, p](const QString& folder, const FileListHashMap& contents) {
		for (const auto& subscription : subscriptions)
			subscription.callback(p, folder, contents);
	});
}

void CController::setPanelContentsChangedListener(Panel p, PanelContentsChangedListener *listener)
{
	// Record it so tabs created later also get it, and attach it to every existing tab of this side.
	_panelContentsListeners[(size_t)p].push_back(listener);
	for (auto& tab : _panels[(size_t)p].tabs)
		tab->addPanelContentsChangedListener(listener);
}

void CController::setCurrentItemChangedListener(Panel p, CurrentItemChangedListener *listener)
{
	_currentItemChangedListeners[(size_t)p].push_back(listener);
	for (auto& tab : _panels[(size_t)p].tabs)
		tab->addCurrentItemChangedListener(listener);
}

void CController::setVolumesChangedListener(CController::IVolumeListObserver *listener)
{
	assert_r(std::find(_volumesChangedListeners.begin(), _volumesChangedListeners.end(), listener) == _volumesChangedListeners.end());
	_volumesChangedListeners.push_back(listener);

	// Force an update
	volumesChanged(true /* Significant change */);
}

void CController::uiThreadTimerTick()
{
	// Tick every tab, not just the active one: a tab that was switched away from may still have an in-flight refresh
	// whose result is queued in its UI-thread queue and needs to be drained.
	for (auto& tabList : _panels)
	{
		for (auto& tab : tabList.tabs)
			tab->uiThreadTimerTick();
	}

	_uiQueue.exec(CExecutionQueue::execAll);
}

void CController::refreshPanelContents(Panel p)
{
	panel(p).refreshFileList();
}

void CController::refreshUnwatchedViews()
{
	for (const Panel p : { Panel::LeftPanel, Panel::RightPanel })
	{
		if (_panels[(size_t)p].tabs.empty()) // After shutdown
			continue;

		if (!panel(p).watchKeepsViewCurrent())
			panel(p).refreshFileList();
	}
}

bool CController::showHiddenFiles() const
{
	return QSettings{}.value(KEY_INTERFACE_SHOW_HIDDEN_FILES, true).toBool();
}

void CController::setShowHiddenFiles(const bool show)
{
	QSettings{}.setValue(KEY_INTERFACE_SHOW_HIDDEN_FILES, show);
	refreshPanelContents(Panel::LeftPanel);
	refreshPanelContents(Panel::RightPanel);
}

#ifdef _WIN32
void CController::refreshPanelsOnRemovedDrive(const QChar driveLetter)
{
	const QString driveRoot = driveLetter + QStringLiteral(":/");
	for (const Panel p : { Panel::LeftPanel, Panel::RightPanel })
	{
		if (_panels[(size_t)p].tabs.empty()) // After shutdown
			continue;

		if (panel(p).currentDirPathPosix().startsWith(driveRoot, Qt::CaseInsensitive))
			panel(p).refreshFileList();
	}
}
#endif

CPanel& CController::createTab(Panel p, qulonglong id)
{
	auto& tabList = _panels[(size_t)p];
	CPanel& tab = *tabList.tabs.emplace_back(std::make_unique<CPanel>(p, _listingThreadPool, _statisticsThreadPool, id, _wakeUiThread));
	attachListenersToTab(p, tab);
	return tab;
}

void CController::attachListenersToTab(Panel p, CPanel& tab)
{
	tab.addPanelContentsChangedListener(this); // The controller listens to persist tab state on navigation (deduped)
	tab.addCurrentPathChangedListener(this);   // ...and to append to the side's visited-locations log on a real path change
	for (auto* listener : _panelContentsListeners[(size_t)p])
		tab.addPanelContentsChangedListener(listener);
	for (auto* listener : _currentItemChangedListeners[(size_t)p])
		tab.addCurrentItemChangedListener(listener);
}

qulonglong CController::addTab(Panel p, const QString& path, bool activate, qulonglong sortingSourceTabId)
{
	std::unique_lock lock(_pluginAccessMutex);
	if (_panels[(size_t)p].tabs.empty())
		return 0;

	const CPanel* sortingSource = nullptr;
	if (sortingSourceTabId != 0)
	{
		const auto sourceIndex = tabIndexById(p, sortingSourceTabId);
		assert_r(sourceIndex.has_value());
		if (sourceIndex)
			sortingSource = _panels[(size_t)p].tabs[*sourceIndex].get(); // Owned through unique_ptr: createTab's vector growth keeps it valid
	}

	CPanel& tab = createTab(p, newTabId());
	if (sortingSource)
		tab.setSorting(sortingSource->sortField(), sortingSource->sortOrder());
	tab.setPath(path, refreshCauseOther); // Fires onCurrentPathChanged -> logs the new tab's path to the visited-locations list
	const qulonglong newId = tab.id();

	if (activate)
		switchActiveTab(p, newId);
	else
		tab.setActive(false);

	savePanelState(p);
	return newId;
}

void CController::showFolderInItsTabOrActiveTab(Panel p, const QString& folder)
{
#ifdef _WIN32
	constexpr Qt::CaseSensitivity pathCaseSensitivity = Qt::CaseInsensitive;
#else
	constexpr Qt::CaseSensitivity pathCaseSensitivity = Qt::CaseSensitive;
#endif
	const QString cleanFolder = QDir::cleanPath(folder);
	for (const qulonglong tabId : tabIds(p))
	{
		if (QDir::cleanPath(tabPath(p, tabId)).compare(cleanFolder, pathCaseSensitivity) == 0)
		{
			setActiveTab(p, tabId);
			return;
		}
	}
	setPath(p, folder, refreshCauseOther);
}

void CController::closeTab(Panel p, qulonglong tabId)
{
	std::unique_lock lock(_pluginAccessMutex);
	auto& tabList = _panels[(size_t)p];
	if (tabList.tabs.empty())
		return;

	if (tabList.tabs.size() == 1)
		return; // A panel always keeps at least one tab

	const auto idx = tabIndexById(p, tabId);
	assert_and_return_r(idx.has_value(), );
	const bool wasActive = (*idx == tabList.activeTab);

	_closedTabPaths[(size_t)p].push_back(tabList.tabs[*idx]->currentDirPathPosix());
	tabList.tabs[*idx]->setActive(false); // Release its watch handle before destruction
	tabList.tabs.erase(tabList.tabs.begin() + (ptrdiff_t)*idx);

	if (tabList.activeTab > *idx)
		--tabList.activeTab; // The active tab shifted left but is still the same tab
	else if (wasActive)
	{
		// The active tab was the one removed: clamp the index and activate whatever now occupies the slot.
		if (tabList.activeTab >= tabList.tabs.size())
			tabList.activeTab = tabList.tabs.size() - 1;
		tabList.tabs[tabList.activeTab]->setActive(true);
		saveDirectoryForCurrentVolume(p);
	}

	savePanelState(p);
}

QString CController::takeLastClosedTabPath(Panel p)
{
	auto& closedTabPaths = _closedTabPaths[(size_t)p];
	if (closedTabPaths.empty())
		return {};

	QString path = std::move(closedTabPaths.back());
	closedTabPaths.pop_back();
	return path;
}

void CController::setActiveTab(Panel p, qulonglong tabId)
{
	std::unique_lock lock(_pluginAccessMutex);
	auto& tabList = _panels[(size_t)p];
	if (tabList.tabs.empty())
		return;

	if (tabList.tabs[tabList.activeTab]->id() == tabId)
		return;

	switchActiveTab(p, tabId);
	savePanelState(p);
}

void CController::switchActiveTab(Panel p, qulonglong tabId)
{
	auto& tabList = _panels[(size_t)p];
	const auto idx = tabIndexById(p, tabId);
	assert_and_return_r(idx.has_value(), );

	tabList.tabs[tabList.activeTab]->setActive(false);
	tabList.activeTab = *idx;
	tabList.tabs[tabList.activeTab]->setActive(true);
	saveDirectoryForCurrentVolume(p);
}

void CController::moveTabPosition(Panel p, qulonglong tabId, size_t newPosition)
{
	std::unique_lock lock(_pluginAccessMutex);
	auto& tabList = _panels[(size_t)p];
	if (tabList.tabs.empty())
		return;

	const auto idx = tabIndexById(p, tabId);
	assert_and_return_r(idx.has_value(), );
	assert_and_return_r(newPosition < tabList.tabs.size(), );

	const size_t oldPosition = *idx;
	if (oldPosition == newPosition)
		return;

	auto movedTab = std::move(tabList.tabs[oldPosition]);
	tabList.tabs.erase(tabList.tabs.begin() + (ptrdiff_t)oldPosition);
	tabList.tabs.insert(tabList.tabs.begin() + (ptrdiff_t)newPosition, std::move(movedTab));

	// Recompute which slot the active tab now occupies, mirroring the same shift the moved tab just caused.
	if (oldPosition == tabList.activeTab)
		tabList.activeTab = newPosition;
	else if (oldPosition < tabList.activeTab && newPosition >= tabList.activeTab)
		--tabList.activeTab; // the active tab shifted left to fill the gap the move left behind
	else if (oldPosition > tabList.activeTab && newPosition <= tabList.activeTab)
		++tabList.activeTab; // the active tab shifted right to make room for the incoming tab

	savePanelState(p);
}

std::optional<size_t> CController::tabIndexById(Panel p, qulonglong tabId) const
{
	const auto& tabList = _panels[(size_t)p];
	for (size_t i = 0; i < tabList.tabs.size(); ++i)
		if (tabList.tabs[i]->id() == tabId)
			return i;
	return std::nullopt;
}

int CController::tabCount(Panel p) const
{
	return (int)_panels[(size_t)p].tabs.size();
}

qulonglong CController::activeTabId(Panel p) const
{
	const auto& tabList = _panels[(size_t)p];
	return tabList.tabs[tabList.activeTab]->id();
}

std::vector<qulonglong> CController::tabIds(Panel p) const
{
	const auto& tabList = _panels[(size_t)p];
	std::vector<qulonglong> ids;
	ids.reserve(tabList.tabs.size());
	for (const auto& tab : tabList.tabs)
		ids.push_back(tab->id());
	return ids;
}

QString CController::tabPath(Panel p, qulonglong tabId) const
{
	const auto& tabList = _panels[(size_t)p];
	const auto idx = tabIndexById(p, tabId);
	assert_and_return_r(idx.has_value(), QString());
	return tabList.tabs[*idx]->currentDirPathPosix();
}

QString CController::tabName(Panel p, qulonglong tabId) const
{
	const auto& tabList = _panels[(size_t)p];
	const auto idx = tabIndexById(p, tabId);
	assert_and_return_r(idx.has_value(), QString());
	const CPanel& tab = *tabList.tabs[*idx];
	return tab.displayMode() == CPanel::SearchResultsMode ? QObject::tr("Search results") : tab.currentDirName();
}

const CPanel& CController::tabById(Panel p, qulonglong tabId) const
{
	const auto idx = tabIndexById(p, tabId);
	assert_r(idx.has_value());
	return *_panels[(size_t)p].tabs[idx.value_or(0)]; // A panel always keeps >= 1 tab, so [0] is a safe release-mode fallback
}

void CController::restorePanelState(Panel p)
{
	const size_t side = (size_t)p;
	QSettings s;

	QStringList tabRecords = s.value(p == Panel::LeftPanel ? KEY_LPANEL_TABS : KEY_RPANEL_TABS).toStringList();
	if (tabRecords.isEmpty())
	{
		// Migration from the pre-tabs single-path setting (also the first-run default): one tab at the legacy location.
		tabRecords.push_back(s.value(p == Panel::LeftPanel ? KEY_LPANEL_PATH : KEY_RPANEL_PATH, QDir::homePath()).toString());
	}

	int activeIndex = s.value(p == Panel::LeftPanel ? KEY_LPANEL_ACTIVE_TAB : KEY_RPANEL_ACTIVE_TAB, 0).toInt();
	if (activeIndex < 0 || activeIndex >= tabRecords.size())
		activeIndex = 0;

	// Cursor hashes of pre-id records only, positionally parallel to the tab list they were written with.
	const QStringList legacyCursors = s.value(p == Panel::LeftPanel ? KEY_LPANEL_TAB_CURSORS : KEY_RPANEL_TAB_CURSORS).toStringList();

	std::vector<PersistedTab> persistedTabs;
	persistedTabs.reserve((size_t)tabRecords.size());
	for (int i = 0; i < tabRecords.size(); ++i)
	{
		PersistedTab tab = parseTabRecord(tabRecords[i]);
		if (tab.id == 0)
		{
			if (i < legacyCursors.size())
				tab.cursorHash = legacyCursors[i].toULongLong();
			tab.id = newTabId();
		}
		persistedTabs.push_back(std::move(tab));
	}

	// v1 restores only the active tab's history (saved under the legacy key).
	const QStringList historyList = s.value(p == Panel::LeftPanel ? KEY_HISTORY_L : KEY_HISTORY_R).toStringList();
	const std::vector<QString> history(historyList.cbegin(), historyList.cend());

	// The side-wide visited-locations log is independent of any tab's lifetime, so it's loaded once here
	// rather than per-tab.
	const QStringList visitedList = s.value(p == Panel::LeftPanel ? KEY_LPANEL_VISITED_LOCATIONS : KEY_RPANEL_VISITED_LOCATIONS).toStringList();
	_visitedLocations[side].addLatest(std::vector<QString>(visitedList.cbegin(), visitedList.cend()));

	auto& tabList = _panels[side];
	for (int i = 0; i < (int)persistedTabs.size(); ++i)
	{
		const PersistedTab& persisted = persistedTabs[(size_t)i];
		CPanel& tab = createTab(p, persisted.id);
		if (i == activeIndex)
			tab.restoreHistory(history);
		if (persisted.sorting)
			tab.setSorting(persisted.sorting->first, persisted.sorting->second);
		// Seed the cursor before the folder is listed: the listing reads it back to position the cursor.
		if (persisted.cursorHash != 0)
			tab.setCurrentItemHashForFolder(persisted.path, persisted.cursorHash, false);
		// The active tab's setPath is deferred below so it's always the most-recently-visited entry in the
		// side-wide visited-locations list on restore, regardless of tab order.
		if (i != activeIndex)
			tab.setPath(persisted.path, refreshCauseOther);
	}
	tabList.activeTab = (size_t)activeIndex;
	tabList.tabs[tabList.activeTab]->setPath(persistedTabs[(size_t)activeIndex].path, refreshCauseOther);
	// The restored tabs are all inactive so far, so this is the only folder listed at startup; the rest are listed
	// when they're first activated.
	tabList.tabs[tabList.activeTab]->setActive(true);
}

void CController::savePanelState(Panel p)
{
	const size_t side = (size_t)p;
	const auto& tabList = _panels[side];
	if (tabList.tabs.empty())
		return;

	QStringList tabRecords;
	for (const auto& tab : tabList.tabs)
	{
		const QString path = tab->currentDirPathPosix();
		tabRecords.push_back(encodeTabRecord(tab->id(), tab->currentItemHashForFolder(path), tab->sortField(), tab->sortOrder(), path));
	}
	const int activeIndex = (int)tabList.activeTab;

	// Dedup: contents-changed also fires on watcher refreshes, where nothing relevant to persistence changed.
	// The records carry the current-item hashes, so a cursor move (e.g. captured at shutdown) isn't swallowed.
	QString signature = QString::number(activeIndex);
	for (const QString& record : tabRecords)
	{
		signature += QChar('\n');
		signature += record;
	}

	if (signature == _lastSavedTabSignature[side])
		return;

	QSettings s;
	s.setValue(p == Panel::LeftPanel ? KEY_LPANEL_TABS : KEY_RPANEL_TABS, tabRecords);
	s.setValue(p == Panel::LeftPanel ? KEY_LPANEL_ACTIVE_TAB : KEY_RPANEL_ACTIVE_TAB, activeIndex);

	// Mirror the active tab's path to the legacy key (back-compat + crash recovery).
	s.setValue(p == Panel::LeftPanel ? KEY_LPANEL_PATH : KEY_RPANEL_PATH, tabList.tabs[tabList.activeTab]->currentDirPathPosix());

	// status() reports this write only after sync().
	// Only AccessError means the write failed: FormatError reports malformed entries read from an existing INI file.
	s.sync();
	if (s.status() == QSettings::AccessError)
	{
		// The signature stays unchanged, so the next call writes again
		qWarning() << "Failed to save the tab state to" << s.fileName();
		return;
	}

	_lastSavedTabSignature[side] = std::move(signature);
}

void CController::saveHistory()
{
	for (const Panel p : { Panel::LeftPanel, Panel::RightPanel })
		saveHistoryList(p);
}

void CController::saveHistoryList(Panel p)
{
	const size_t side = (size_t)p;
	const auto& tabList = _panels[side];
	if (tabList.tabs.empty())
		return;

	QSettings s;
	const CPanel& activeTab = *tabList.tabs[tabList.activeTab];
	const auto& historyDeque = activeTab.history().list();
	s.setValue(p == Panel::LeftPanel ? KEY_HISTORY_L : KEY_HISTORY_R, QStringList(historyDeque.cbegin(), historyDeque.cend()));

	const auto& visitedDeque = _visitedLocations[side].list();
	s.setValue(p == Panel::LeftPanel ? KEY_LPANEL_VISITED_LOCATIONS : KEY_RPANEL_VISITED_LOCATIONS, QStringList(visitedDeque.cbegin(), visitedDeque.cend()));
}

void CController::onPanelContentsChanged(Panel p, qulonglong tabId, FileListRefreshCause /*operation*/, const PanelContentsChange& /*change*/)
{
	savePanelState(p); // Every tab is persisted, so this deliberately doesn't filter by tabId

	if (_panelContentsSubscriptions.empty() || tabId != activeTabId(p))
		return; // Plugins are shown the tab the user is looking at, not background tabs

	publishPanelContents(p);
}

void CController::onPanelContentsInvalidated(Panel /*p*/, qulonglong /*tabId*/)
{
	// Nothing to persist yet: the cursor hash for the folder being navigated to is only meaningful once its
	// contents are in, and the path is saved by the contents-changed notification that follows.
}

void CController::onCurrentPathChanged(Panel p, const QString& newPath)
{
	_visitedLocations[(size_t)p].addLatest(newPath);
}

CController::ItemActivationResult CController::itemActivated(qulonglong itemHash, Panel p)
{
	const auto item = panel(p).itemByHash(itemHash);
	if (!item.isValid())
		return { FileOperationResultCode::ObjectDoesntExist };

	if (item.isBundle()) // macOS app bundle: opening it launches the app
		return { FileOperationResultCode::Ok, {}, item.fullAbsolutePath() };
	else if (item.isDir())
	{
		// Attempting to enter this dir
		return { setPath(p, item.fullAbsolutePath(), item.isCdUp() ? refreshCauseCdUp : refreshCauseForwardNavigation) };
	}
	else if (item.isFile())
	{
#ifdef _WIN32
		const bool isProgram = item.isExecutable();
#else
		// Filesystems without permissions, such as FAT and NTFS mounts, usually mark every file executable
		const bool isProgram = item.isExecutable() && OsShell::isProgramFile(item.fullAbsolutePath());
#endif
		return { FileOperationResultCode::Ok, {}, item.fullAbsolutePath(), isProgram };
	}

	return { FileOperationResultCode::Fail };
}

std::optional<UserMessage> CController::switchToVolume(Panel p, uint64_t id)
{
	const QString drivePath = volumePathById(id);

	QString path;
	const auto currentVolume = currentVolumeInfo(otherPanelPosition(p));
	if (currentVolume && drivePath == currentVolume->rootObjectInfo.fullAbsolutePath())
		path = otherPanel(p).currentDirPathPosix();
	else
		path = toPosixSeparators(QSettings{}.value(p == Panel::LeftPanel ? QString{KEY_LAST_PATH_FOR_DRIVE_L}.arg(QString::fromLatin1(drivePath.toUtf8().toHex())) : QString{KEY_LAST_PATH_FOR_DRIVE_R}.arg(QString::fromLatin1(drivePath.toUtf8().toHex())), drivePath).toString());

	if (setPath(p, path, refreshCauseOther) == FileOperationResultCode::Ok)
		return {};
	return UserMessage{ MessageSeverity::Information, QObject::tr("Failed to switch volume"),
		QObject::tr("The volume %1 is inaccessible (locked or doesn't exist).").arg(drivePath) };
}

void CController::activePanelChanged(Panel p)
{
	assert_and_return_r(p == Panel::LeftPanel || p == Panel::RightPanel, );
	std::unique_lock lock(_pluginAccessMutex);
	if (_panels[(size_t)p].tabs.empty())
		return;

	_activePanel = p;
}

void CController::setTabSorting(Panel p, qulonglong tabId, FileListSortField field, Qt::SortOrder order)
{
	const auto index = tabIndexById(p, tabId);
	assert_and_return_r(index, );
	CPanel& tab = *_panels[(size_t)p].tabs[*index];
	if (tab.sortField() == field && tab.sortOrder() == order)
		return;

	tab.setSorting(field, order);
	savePanelState(p);
}

void CController::deselectCopiedItems(Panel p, qulonglong tabId, const std::vector<qulonglong>& sourceHashes, const OperationSummary& summary)
{
	if (summary.status != CompletionStatus::Completed || summary.failedItems != 0 || summary.skippedItems != 0)
		return;

	if (const auto index = tabIndexById(p, tabId))
		_panels[(size_t)p].tabs[*index]->setItemsSelected(sourceHashes, false);
}

// Navigates specified panel up the directory tree
void CController::navigateUp(Panel p)
{
	panel(p).navigateUp();
	notifyCurrentVolumeChanged(p);
	saveDirectoryForCurrentVolume(p);
}

// Go to the previous location from history, if any
void CController::navigateBack(Panel p)
{
	panel(p).navigateBack();
	saveDirectoryForCurrentVolume(p);
	notifyCurrentVolumeChanged(p);
}

// Go to the next location from history, if any
void CController::navigateForward(Panel p)
{
	panel(p).navigateForward();
	saveDirectoryForCurrentVolume(p);
	notifyCurrentVolumeChanged(p);
}

// Sets the specified path, if possible. Otherwise reverts to the previously set path
FileOperationResultCode CController::setPath(Panel p, const QString &path, FileListRefreshCause operation)
{
	const FileOperationResultCode result = panel(p).setPath(path, operation);
	// The visited-locations log is updated via CPanel's onCurrentPathChanged callback, not here.

	saveDirectoryForCurrentVolume(p);
	notifyCurrentVolumeChanged(p);
	return result;
}

void CController::goToItem(Panel p, const CFileSystemObject& item)
{
	panel(p).goToItem(item);
	saveDirectoryForCurrentVolume(p);
	notifyCurrentVolumeChanged(p);
}

std::optional<UserMessage> CController::goToTypedPath(Panel p, QString text)
{
	text.remove('"');
	const QString path = resolveUserPath(text, panel(p).currentDirPathPosix());
	if (path.isEmpty())
		return {};

	if (setPath(p, path, refreshCauseOther) != FileOperationResultCode::DirNotAccessible)
		return {};
	return UserMessage{ MessageSeverity::Information, QObject::tr("Failed to set the path"),
		QObject::tr("The path %1 is inaccessible (locked or doesn't exist). Setting the closest accessible path instead.").arg(text) };
}

std::optional<UserMessage> CController::createFolder(Panel p, const QString& relativePath)
{
	const auto parent = parseOperationPath(panel(p).currentDirPathPosix());
	assert_and_return_r(parent, std::nullopt);

	const EntryCreationResult result = createNewFolder(*parent, relativePath);
	if (result.createdInParent)
		setCurrentItemHashForCurrentFolder(p, CFileSystemObject{ result.createdInParent->value() }.hash());
	return entryCreationMessage(result, relativePath);
}

std::optional<UserMessage> CController::createFile(Panel p, const QString& name)
{
	const auto parent = parseOperationPath(panel(p).currentDirPathPosix());
	assert_and_return_r(parent, std::nullopt);

	const EntryCreationResult result = createNewFile(*parent, name);
	if (result.createdInParent)
		setCurrentItemHashForCurrentFolder(p, CFileSystemObject{ result.createdInParent->value() }.hash());
	return entryCreationMessage(result, name);
}

InlineRenameResult CController::renameItem(Panel p, qulonglong itemHash, const QString& newName, const InlineRenameReplacement fileReplacement)
{
	const CFileSystemObject item = itemByHash(p, itemHash);
	if (!item.isValid() || item.isCdUp())
		return { .status = InlineRenameStatus::NothingToDo };

	const auto source = parseOperationPath(item.fullAbsolutePath());
	assert_and_return_r(source, { .status = InlineRenameStatus::NothingToDo }); // A listed item has a valid absolute path

	const InlineRenameResult result = inlineRename(*source, newName, fileReplacement);
	if (result.status != InlineRenameStatus::Renamed && result.status != InlineRenameStatus::NothingToDo)
		return result;

	// Only an accepted name gets here, so child()'s precondition holds
	const CFileSystemObject renamed{ source->parent().child(newName).value() };
	setCurrentItemHashForCurrentFolder(p, renamed.hash());
	if (result.status == InlineRenameStatus::Renamed)
		itemsRenamed({ { item.fullAbsolutePath(), renamed.fullAbsolutePath() } });
	return result;
}

void CController::itemsRenamed(const std::vector<std::pair<QString, QString>>& renamedPaths)
{
	if (renamedPaths.empty())
		return;

	for (const Panel side : { Panel::LeftPanel, Panel::RightPanel })
		panel(side).itemsRenamed(renamedPaths);
}

// Calculates directory size, stores it in the corresponding CFileSystemObject and sends data change notification
void CController::displayDirSize(Panel p, qulonglong dirHash)
{
	panel(p).displayDirSize(dirHash);
}

void CController::displayEachDirSize(const Panel p)
{
	std::vector<qulonglong> dirHashes;
	panel(p).readCommittedContents([&dirHashes](const QString& /*folder*/, const FileListHashMap& items) {
		for (const auto& [hash, item] : items)
		{
			if (item.isDir() && !item.isCdUp())
				dirHashes.push_back(hash);
		}
	});

	for (const qulonglong hash : dirHashes)
		displayDirSize(p, hash);
}

void CController::moveToTrash(QStringList paths, const DeletionBackend backend, std::function<void(const std::vector<OsShell::TrashFailure>&)> onFailures)
{
	std::vector<OsShell::TrashFailure> (*trash)(const QStringList&) = nullptr;
	if (backend == DeletionBackend::QtTrash)
		trash = &OsShell::moveItemsToTrashThroughQt;
#ifdef __APPLE__
	else if (backend == DeletionBackend::NativeShellTrash)
		trash = &OsShell::moveItemsToTrashThroughNSWorkspace;
#endif
	assert_and_return_r(trash, );

	_workerPool.enqueue([this, trash, paths = std::move(paths), onFailures = std::move(onFailures)] {
		execOnUiThread([this, onFailures, failures = trash(paths)] {
			refreshUnwatchedViews();
			if (!failures.empty())
				onFailures(failures);
		});
	});
}

void CController::showAllFilesFromCurrentFolderAndBelow(Panel p)
{
	panel(p).showAllFilesFromCurrentFolderAndBelow();
}

void CController::showSearchResults(Panel p, QStringList paths)
{
	panel(p).showSearchResults(std::move(paths));
	saveDirectoryForCurrentVolume(p);
	notifyCurrentVolumeChanged(p);
}

// Designates a new current item (e. g. a folder is being renamed and we want to keep the cursor on it).
// Applies to whichever folder the given panel is currently showing.
void CController::setCurrentItemHashForCurrentFolder(Panel p, qulonglong newCurrentItemHash, const bool notifyUi)
{
	panel(p).setCurrentItemHashForFolder(panel(p).currentDirPathPosix(), newCurrentItemHash, notifyUi);
}

const CPanel &CController::panel(Panel p) const
{
	switch (p)
	{
	case Panel::LeftPanel:
	case Panel::RightPanel:
	{
		const TabList& tabList = _panels[(size_t)p];
		assert_r(!tabList.tabs.empty());
		return *tabList.tabs[tabList.activeTab];
	}
	default:
		assert_unconditional_r("Unknown panel");
		return *_panels[(size_t)Panel::RightPanel].tabs[_panels[(size_t)Panel::RightPanel].activeTab];
	}
}

CPanel& CController::panel(Panel p)
{
	switch (p)
	{
	case Panel::LeftPanel:
	case Panel::RightPanel:
	{
		TabList& tabList = _panels[(size_t)p];
		assert_r(!tabList.tabs.empty());
		return *tabList.tabs[tabList.activeTab];
	}
	default:
		assert_unconditional_r("Unknown panel");
		return *_panels[(size_t)Panel::RightPanel].tabs[_panels[(size_t)Panel::RightPanel].activeTab];
	}
}

const CPanel &CController::otherPanel(Panel p) const
{
	return panel(otherPanelPosition(p));
}

CPanel& CController::otherPanel(Panel p)
{
	return panel(otherPanelPosition(p));
}


Panel CController::otherPanelPosition(Panel p)
{
	switch (p)
	{
	case Panel::LeftPanel:
		return Panel::RightPanel;
	case Panel::RightPanel:
		return Panel::LeftPanel;
	default:
		assert_unconditional_r("Unknown panel");
		return Panel::LeftPanel;
	}
}

Panel CController::activePanelPosition() const
{
	std::shared_lock lock(_pluginAccessMutex);
	return _activePanel;
}

const CPanel& CController::activePanel() const
{
	return panel(activePanelPosition());
}

CPanel& CController::activePanel()
{
	return panel(activePanelPosition());
}

std::vector<QString> CController::recentFolders(const Panel p) const
{
	std::vector<QString> folders;
	std::unordered_set<QString> listed;
	for (const Panel side : { p, otherPanelPosition(p) })
	{
		const CHistoryList<QString>& visited = _visitedLocations[(size_t)side];
		for (auto it = visited.rbegin(); it != visited.rend(); ++it)
		{
			if (listed.insert(*it).second)
				folders.push_back(*it);
		}
	}
	return folders;
}

CThreadPool& CController::threadPool()
{
	return _workerPool;
}

CThreadPool& CController::statisticsThreadPool()
{
	return _statisticsThreadPool;
}

std::vector<qulonglong> CController::selectedItemsHashes(Panel p) const
{
	if (p == Panel::UnknownPanel)
		return {};

	std::shared_lock lock(_pluginAccessMutex);
	if (_panels[(size_t)p].tabs.empty())
		return {};

	return panel(p).selectedItemHashes();
}

QString CController::currentFolderPath(Panel p) const
{
	if (p == Panel::UnknownPanel)
		return {};

	std::shared_lock lock(_pluginAccessMutex);
	if (_panels[(size_t)p].tabs.empty())
		return {};

	return panel(p).currentDirPathPosix();
}

CFileSystemObject CController::currentItem(Panel p) const
{
	if (p == Panel::UnknownPanel)
		return {};

	std::shared_lock lock(_pluginAccessMutex);
	if (_panels[(size_t)p].tabs.empty())
		return {};

	return panel(p).currentItem();
}

CFileSystemObject CController::itemByHash( Panel p, qulonglong hash ) const
{
	return panel(p).itemByHash(hash);
}

std::vector<VolumeInfo> CController::volumes() const
{
	return _volumeEnumerator.volumes();
}

std::optional<VolumeInfo> CController::currentVolumeInfo(Panel p) const
{
	const auto currentDirectoryObject = CFileSystemObject(panel(p).currentDirPathNative());
	return volumeInfoForObject(currentDirectoryObject);
}

std::optional<VolumeInfo> CController::volumeInfoForObject(const CFileSystemObject &object) const noexcept
{
	const auto volumes = _volumeEnumerator.volumes();
	const QString path = object.fullAbsolutePath();
#ifdef _WIN32
	// By spelling: a substituted drive shares its volume's identity, and reading an identity opens the drive.
	const auto infoIt = std::find_if(cbegin_to_end(volumes), [&path](const VolumeInfo& item) {
		const QString root = item.rootObjectInfo.fullAbsolutePath();
		return !root.isEmpty() && path.startsWith(root, Qt::CaseInsensitive);
	});

	if (infoIt == volumes.cend())
		return {};

	return *infoIt;
#else
	// By device: a path reached through a link into another mount belongs to that mount's volume.
	const auto device = deviceIdForPath(path);
	if (!device)
		return {};

	// Volumes can share a device, as the "home" shortcut does with the root: the deepest one holding the path wins.
	const VolumeInfo* match = nullptr;
	qsizetype matchedRootLength = -1;
	for (const VolumeInfo& item : volumes)
	{
		const QString root = item.rootObjectInfo.fullAbsolutePath();
		if (deviceIdForPath(root) != device)
			continue;

		const qsizetype rootLength = path.startsWith(root) ? root.length() : 0;
		if (rootLength > matchedRootLength)
		{
			match = &item;
			matchedRootLength = rootLength;
		}
	}

	if (!match)
		return {};

	return *match;
#endif
}

std::optional<VolumeInfo> CController::volumeInfoById(uint64_t id) const
{
	return _volumeEnumerator.volumeById(id);
}

CFavoriteLocations& CController::favoriteLocations()
{
	return _favoriteLocations;
}

// Returns hash of an item that was the last selected in the specified dir
qulonglong CController::currentItemHashForFolder(Panel p, const QString &dir) const
{
	return panel(p).currentItemHashForFolder(dir);
}

qulonglong CController::currentItemHash()
{
	return activePanel().currentItemHashForFolder(activePanel().currentDirPathPosix());
}

CFileSystemObject CController::currentItem()
{
	std::shared_lock lock(_pluginAccessMutex);
	if (_activePanel == Panel::UnknownPanel)
		return {};

	return panel(_activePanel).currentItem();
}

void CController::volumesChanged(bool significantChange) noexcept
{
	const auto drives = _volumeEnumerator.volumes();

	for (auto& listener: _volumesChangedListeners)
	{
		listener->volumesChanged(drives, Panel::RightPanel, significantChange);
		listener->volumesChanged(drives, Panel::LeftPanel, significantChange);
	}

	if (!significantChange)
		return;

	// A panel's watch is released when its volume is locked for eject, before the volume goes away: a panel left without
	// a ready volume is refreshed, which finds its folder gone and moves the panel to an accessible one.
	for (const Panel p : { Panel::LeftPanel, Panel::RightPanel })
	{
		if (_panels[(size_t)p].tabs.empty()) // The first enumeration runs before the tabs are restored
			continue;

		if (const auto volume = currentVolumeInfo(p); !volume || !volume->isReady)
			panel(p).refreshFileList();
	}
}

void CController::notifyCurrentVolumeChanged(Panel p) noexcept
{
	for (auto& listener: _volumesChangedListeners)
		listener->currentVolumeChanged(p);
}

QString CController::volumePathById(uint64_t id) const
{
	const auto info = _volumeEnumerator.volumeById(id);
	return info ? info->rootObjectInfo.fullAbsolutePath() : QString{};
}

void CController::saveDirectoryForCurrentVolume(Panel p)
{
	const auto currentVolume = currentVolumeInfo(p);
	if (!currentVolume) // A network share, or anything else outside the enumerated volumes: no drive to key by
		return;

	const QString drivePath = currentVolume->rootObjectInfo.fullAbsolutePath();
	QSettings().setValue(p == Panel::LeftPanel ? QString{KEY_LAST_PATH_FOR_DRIVE_L}.arg(QString::fromLatin1(drivePath.toUtf8().toHex())) : QString{KEY_LAST_PATH_FOR_DRIVE_R}.arg(QString::fromLatin1(drivePath.toUtf8().toHex())), panel(p).currentDirPathPosix());
}
