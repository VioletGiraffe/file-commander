#pragma once

#include "filelistwidget/cfilelistview.h"

#include "cpanel.h"

#include <optional>
#include <utility>
#include <vector>

struct TabViewState {
	CFileListView::ColumnLayout columnLayout;
	int thumbnailSize = 0; // CFileListModel::setThumbnailSize()
};

// Each tab's view state by tab id, one store per side
using TabViewStates = std::vector<std::pair<qulonglong, TabViewState>>;

// Skips the records it cannot read
[[nodiscard]] TabViewStates loadTabViewStates(Panel side);
// Also removes the side's legacy header state
void saveTabViewStates(Panel side, const TabViewStates& states);

// The side's QHeaderView::saveState() blob, in settings older than the per-tab layouts
struct LegacySideHeaderState {
	CFileListView::ColumnLayout columnLayout;
	std::optional<std::pair<FileListSortField, Qt::SortOrder>> sorting;
};
// Defaults when the blob is absent or unreadable
[[nodiscard]] LegacySideHeaderState loadLegacySideHeaderState(Panel side);
