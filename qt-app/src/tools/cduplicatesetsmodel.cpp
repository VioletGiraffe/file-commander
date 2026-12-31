#include "cduplicatesetsmodel.h"

#include "filesystemhelperfunctions.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "qtcore_helpers/displayformatting.hpp"
#include "utils/naturalsorting/cnaturalsorterqcollator.h"


#include <algorithm>
#include <utility>

void CDuplicateSetsModel::addSets(std::vector<DuplicateSet> sets)
{
	for (DuplicateSet& set : sets)
	{
		++_totals.sets;
		_totals.files += set.files.size();
		_totals.bytesToFree += set.bytesToFree();

		const auto position = std::ranges::upper_bound(_sets, set,
			[this](const DuplicateSet& left, const DuplicateSet& right) { return sortsBefore(left, right); },
			[](const std::unique_ptr<DuplicateSet>& listedSet) -> const DuplicateSet& { return *listedSet; });
		const int row = static_cast<int>(position - _sets.begin());

		beginInsertRows({}, row, row);
		_sets.insert(position, std::make_unique<DuplicateSet>(std::move(set)));
		endInsertRows();
	}
}

void CDuplicateSetsModel::clear()
{
	beginResetModel();
	_sets.clear();
	_totals = {};
	endResetModel();
}

const DuplicateSet& CDuplicateSetsModel::setAt(const int row) const
{
	return *_sets[static_cast<size_t>(row)];
}

QStringList CDuplicateSetsModel::filePaths() const
{
	QStringList paths;
	paths.reserve(static_cast<qsizetype>(_totals.files));
	for (const auto& set : _sets)
	{
		for (const CFileSystemObject& file : set->files)
			paths.push_back(file.fullAbsolutePath());
	}
	return paths;
}

void CDuplicateSetsModel::sort(const int column, const Qt::SortOrder order)
{
	// -1: the view's header shows no sort indicator
	if (column < 0 || column >= NumberOfColumns)
		return;

	emit layoutAboutToBeChanged({}, QAbstractItemModel::VerticalSortHint);

	const QModelIndexList oldIndexes = persistentIndexList();
	std::vector<const DuplicateSet*> indexedSets;
	indexedSets.reserve(static_cast<size_t>(oldIndexes.size()));
	for (const QModelIndex& index : oldIndexes)
		indexedSets.push_back(&setAt(index.row()));

	_sortColumn = static_cast<Column>(column);
	_sortOrder = order;
	std::ranges::stable_sort(_sets, [this](const auto& left, const auto& right) { return sortsBefore(*left, *right); });

	// One search per index: there are only a few, of the current and the selected row
	QModelIndexList newIndexes;
	newIndexes.reserve(oldIndexes.size());
	for (qsizetype i = 0; i < oldIndexes.size(); ++i)
	{
		const auto set = std::ranges::find(_sets, indexedSets[static_cast<size_t>(i)], [](const auto& listedSet) -> const DuplicateSet* { return listedSet.get(); });
		newIndexes.push_back(createIndex(static_cast<int>(set - _sets.begin()), oldIndexes[i].column()));
	}
	changePersistentIndexList(oldIndexes, newIndexes);

	emit layoutChanged({}, QAbstractItemModel::VerticalSortHint);
}

int CDuplicateSetsModel::rowCount(const QModelIndex& parent) const
{
	return parent.isValid() ? 0 : static_cast<int>(_sets.size());
}

int CDuplicateSetsModel::columnCount(const QModelIndex& parent) const
{
	return parent.isValid() ? 0 : NumberOfColumns;
}

QVariant CDuplicateSetsModel::data(const QModelIndex& index, const int role) const
{
	if (!index.isValid())
		return {};

	const DuplicateSet& set = setAt(index.row());
	if (role == Qt::TextAlignmentRole && index.column() != NameColumn)
		return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
	if (role == Qt::ToolTipRole && index.column() == NameColumn)
		return toNativeSeparators(set.files.front().fullAbsolutePath());
	if (role != Qt::DisplayRole)
		return {};

	switch (static_cast<Column>(index.column()))
	{
	case NameColumn: return set.files.front().fullName().toString();
	case CopiesColumn: return static_cast<qulonglong>(set.files.size());
	case FileSizeColumn: return fileSizeToString(set.fileSize());
	case BytesToFreeColumn: return fileSizeToString(set.bytesToFree());
	case NumberOfColumns: break;
	}
	return {};
}

QVariant CDuplicateSetsModel::headerData(const int section, const Qt::Orientation orientation, const int role) const
{
	if (orientation != Qt::Horizontal)
		return {};
	if (role == Qt::TextAlignmentRole && section != NameColumn)
		return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
	if (role != Qt::DisplayRole)
		return {};

	switch (static_cast<Column>(section))
	{
	case NameColumn: return tr("Name");
	case CopiesColumn: return tr("Copies");
	case FileSizeColumn: return tr("Size");
	case BytesToFreeColumn: return tr("To free");
	case NumberOfColumns: break;
	}
	return {};
}

bool CDuplicateSetsModel::sortsBefore(const DuplicateSet& left, const DuplicateSet& right) const
{
	const DuplicateSet& first = _sortOrder == Qt::AscendingOrder ? left : right;
	const DuplicateSet& second = _sortOrder == Qt::AscendingOrder ? right : left;
	switch (_sortColumn)
	{
	case NameColumn: return NaturalSort::lessCaseInsensitive(first.files.front().fullName(), second.files.front().fullName());
	case CopiesColumn: return first.files.size() < second.files.size();
	case FileSizeColumn: return first.fileSize() < second.fileSize();
	case BytesToFreeColumn: return first.bytesToFree() < second.bytesToFree();
	case NumberOfColumns: break;
	}

	assert_unconditional_r("Not a column to sort by");
	return false;
}
