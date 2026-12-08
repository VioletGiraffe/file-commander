#include "tabviewstates.h"

#include "columns.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "qtcore_helpers/qstring_helpers.hpp"


DISABLE_COMPILER_WARNINGS
#include <QHeaderView>
#include <QSettings>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <array>
#include <cmath>
#include <type_traits>
#include <utility>

#define KEY_LPANEL_TAB_VIEW_STATES QSL("Ui/LPanel/TabViewStates")
#define KEY_RPANEL_TAB_VIEW_STATES QSL("Ui/RPanel/TabViewStates")
#define KEY_LPANEL_LEGACY_HEADER_STATE QSL("Ui/LPanel/State")
#define KEY_RPANEL_LEGACY_HEADER_STATE QSL("Ui/RPanel/State")

static QString tabViewStatesKey(const Panel side)
{
	return side == Panel::LeftPanel ? KEY_LPANEL_TAB_VIEW_STATES : KEY_RPANEL_TAB_VIEW_STATES;
}

static QString legacyHeaderStateKey(const Panel side)
{
	return side == Panel::LeftPanel ? KEY_LPANEL_LEGACY_HEADER_STATE : KEY_RPANEL_LEGACY_HEADER_STATE;
}

template <typename T>
static QString commaSeparated(const std::array<T, NumberOfColumns>& values)
{
	QStringList items;
	for (const T value : values)
	{
		if constexpr (std::is_floating_point_v<T>)
			items.push_back(QString::number(static_cast<double>(value)));
		else
			items.push_back(QString::number(value));
	}

	return items.join(',');
}

// Parses the two fields saveTabViewStates() writes for a layout. Empty if they don't hold a valid layout.
static std::optional<CFileDetailsView::ColumnLayout> parseColumnLayout(const QString& widthShares, const QString& visualOrder)
{
	const QStringList shareFields = widthShares.split(','), orderFields = visualOrder.split(',');
	if (shareFields.size() != NumberOfColumns || orderFields.size() != NumberOfColumns)
		return {};

	CFileDetailsView::ColumnLayout layout;
	std::array<bool, NumberOfColumns> columnPlaced{};
	float totalShare = 0.0f;
	for (int i = 0; i < NumberOfColumns; ++i)
	{
		bool shareParsed = false, columnParsed = false;
		const float share = shareFields[i].toFloat(&shareParsed);
		const int column = orderFields[i].toInt(&columnParsed);
		if (!shareParsed || !std::isfinite(share) || share < 0.0f || !columnParsed || column < 0 || column >= NumberOfColumns || columnPlaced[(size_t)column])
			return {};

		columnPlaced[(size_t)column] = true;
		totalShare += share;
		layout.widthShares[(size_t)i] = share;
		layout.visualOrder[(size_t)i] = column;
	}

	if (totalShare <= 0.0f)
		return {};

	return layout;
}

TabViewStates loadTabViewStates(const Panel side)
{
	const QStringList records = QSettings{}.value(tabViewStatesKey(side)).toStringList();

	TabViewStates states;
	states.reserve((size_t)records.size());
	for (const QString& record : records)
	{
		// id, column widths, column order; then, where they differ from the defaults, the details view's thumbnail size, the view and
		// the thumbnail view's size
		const QStringList fields = record.split('|');
		if (fields.size() != 3 && fields.size() != 4 && fields.size() != 6)
			continue; // Written by another version of this format

		bool idParsed = false;
		const qulonglong tabId = fields[0].toULongLong(&idParsed);
		if (!idParsed)
			continue;

		TabViewState state;
		if (fields.size() >= 4)
		{
			bool sizeParsed = false;
			state.detailsThumbnailSize = fields[3].toInt(&sizeParsed);
			if (!sizeParsed || state.detailsThumbnailSize < 0)
				continue;
		}

		if (fields.size() == 6)
		{
			bool modeParsed = false, sizeParsed = false;
			const int mode = fields[4].toInt(&modeParsed);
			state.thumbnailViewSize = fields[5].toInt(&sizeParsed);
			if (!modeParsed || (mode != (int)FileListViewMode::Details && mode != (int)FileListViewMode::Thumbnails) || !sizeParsed || state.thumbnailViewSize <= 0)
				continue;

			state.viewMode = (FileListViewMode)mode;
		}

		const auto columnLayout = parseColumnLayout(fields[1], fields[2]);
		if (!columnLayout)
			continue;

		state.columnLayout = *columnLayout;
		states.emplace_back(tabId, state);
	}

	return states;
}

void saveTabViewStates(const Panel side, const TabViewStates& states)
{
	QStringList records;
	records.reserve((qsizetype)states.size());
	for (const auto& [tabId, state] : states)
	{
		// Every field is numbers and commas, which can't contain the separator, so no escaping is needed.
		QString record = QString::number(tabId) + '|' + commaSeparated(state.columnLayout.widthShares) + '|' + commaSeparated(state.columnLayout.visualOrder);
		// Only where they differ from the defaults: a version that reads fewer fields keeps the other tabs' layouts
		const TabViewState defaults;
		const bool thumbnailViewStateSet = state.viewMode != defaults.viewMode || state.thumbnailViewSize != defaults.thumbnailViewSize;
		if (state.detailsThumbnailSize != defaults.detailsThumbnailSize || thumbnailViewStateSet)
			record += '|' + QString::number(state.detailsThumbnailSize);
		if (thumbnailViewStateSet)
			record += '|' + QString::number((int)state.viewMode) + '|' + QString::number(state.thumbnailViewSize);

		records.push_back(std::move(record));
	}

	QSettings s;
	s.setValue(tabViewStatesKey(side), records);
	s.remove(legacyHeaderStateKey(side)); // Replaced by the store above
}

LegacySideHeaderState loadLegacySideHeaderState(const Panel side)
{
	LegacySideHeaderState state;
	// A detached header decodes the blob without disturbing the live one
	QHeaderView header{ Qt::Horizontal };
	if (!header.restoreState(QSettings{}.value(legacyHeaderStateKey(side)).toByteArray()))
		return state;

	if (const auto columnLayout = CFileDetailsView::columnLayoutOf(header))
		state.columnLayout = *columnLayout;

	// The sort indicator is the only record of how the side was sorted
	const int sortColumn = header.sortIndicatorSection();
	if (sortColumn >= 0 && sortColumn < NumberOfColumns)
		state.sorting.emplace(sortFieldOf(sortColumn), header.sortIndicatorOrder());

	return state;
}
