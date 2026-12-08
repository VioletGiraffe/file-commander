#pragma once

#include "filelistwidget/cfiledetailsview.h"

#include "cpanel.h"

#include <optional>
#include <utility>
#include <vector>

// Persisted as the number: a new mode goes at the end
enum class FileListViewMode { Details, Thumbnails, Brief };

struct TabViewState {
	CFileDetailsView::ColumnLayout columnLayout;
	FileListViewMode viewMode = FileListViewMode::Details;
	// CFileListModel::setThumbnailSize() in the details and the thumbnail view: 0 shows icons, which the thumbnail view never does.
	// The brief view always shows icons.
	int detailsThumbnailSize = 0, thumbnailViewSize = 128;
};

// Each tab's view state by tab id, one store per side
using TabViewStates = std::vector<std::pair<qulonglong, TabViewState>>;

// Skips the records it cannot read
[[nodiscard]] TabViewStates loadTabViewStates(Panel side);
// Also removes the side's legacy header state
void saveTabViewStates(Panel side, const TabViewStates& states);

// The side's QHeaderView::saveState() blob, in settings older than the per-tab layouts
struct LegacySideHeaderState {
	CFileDetailsView::ColumnLayout columnLayout;
	std::optional<std::pair<FileListSortField, Qt::SortOrder>> sorting;
};
// Defaults when the blob is absent or unreadable
[[nodiscard]] LegacySideHeaderState loadLegacySideHeaderState(Panel side);
