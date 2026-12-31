#include "cduplicatesetsmodel.h"

#include "filesystemhelperfunctions.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "qtcore_helpers/displayformatting.hpp"
#include "utils/naturalsorting/cnaturalsorterqcollator.h"


DISABLE_COMPILER_WARNINGS
#include <QSet>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <utility>

void CDuplicateSetsModel::addSets(std::vector<DuplicateSet> sets)
{
	// Changed marks leave the order outdated, and the search for a position requires a sorted list
	if (_sortColumn == MarkedColumn && !sets.empty())
		sort(_sortColumn, _sortOrder);

	for (DuplicateSet& set : sets)
	{
		++_totals.sets;
		_totals.files += set.files.size();
		_totals.bytesToFree += set.bytesToFree();

		auto newSet = std::make_unique<CMarkedDuplicateSet>(std::move(set));
		const auto position = std::ranges::upper_bound(_sets, newSet, [this](const auto& left, const auto& right) { return sortsBefore(*left, *right); });
		const int row = static_cast<int>(position - _sets.begin());

		beginInsertRows({}, row, row);
		_sets.insert(position, std::move(newSet));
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

void CDuplicateSetsModel::removeFiles(const QStringList& paths)
{
	const QSet<QString> removedPaths{ paths.cbegin(), paths.cend() };
	_totals = {};
	for (const auto& set : _sets)
	{
		set->removeFiles([&removedPaths](const CFileSystemObject& file) { return removedPaths.contains(file.fullAbsolutePath()); });
		if (set->set().files.size() < 2)
			continue;

		++_totals.sets;
		_totals.files += set->set().files.size();
		_totals.bytesToFree += set->set().bytesToFree();
	}

	// Adjacent rows are removed together, from the bottom up
	const auto isDuplicateSet = [](const auto& set) { return set->set().files.size() > 1; };
	for (auto end = _sets.end(); end != _sets.begin(); )
	{
		if (isDuplicateSet(*(end - 1)))
		{
			--end;
			continue;
		}

		auto begin = end - 1;
		while (begin != _sets.begin() && !isDuplicateSet(*(begin - 1)))
			--begin;
		beginRemoveRows({}, static_cast<int>(begin - _sets.begin()), static_cast<int>(end - _sets.begin()) - 1);
		end = _sets.erase(begin, end);
		endRemoveRows();
	}

	sort(_sortColumn, _sortOrder); // The remaining sets changed
}

const CMarkedDuplicateSet& CDuplicateSetsModel::markedSetAt(const int row) const
{
	return *_sets[static_cast<size_t>(row)];
}

QStringList CDuplicateSetsModel::filePaths() const
{
	QStringList paths;
	paths.reserve(static_cast<qsizetype>(_totals.files));
	for (const auto& set : _sets)
	{
		for (const CFileSystemObject& file : set->set().files)
			paths.push_back(file.fullAbsolutePath());
	}
	return paths;
}

bool CDuplicateSetsModel::setMarked(const int row, const size_t fileIndex, const bool marked)
{
	if (!_sets[static_cast<size_t>(row)]->setMarked(fileIndex, marked))
		return false;

	const QModelIndex changed = index(row, MarkedColumn);
	emit dataChanged(changed, changed);
	return true;
}

void CDuplicateSetsModel::changeAllMarks(const std::function<void (CMarkedDuplicateSet& set)>& changeMarks)
{
	if (_sets.empty())
		return;

	for (const auto& set : _sets)
		changeMarks(*set);
	emit dataChanged(index(0, MarkedColumn), index(rowCount() - 1, MarkedColumn));
}

CDuplicateSetsModel::MarkedTotals CDuplicateSetsModel::markedTotals() const
{
	MarkedTotals totals;
	for (const auto& set : _sets)
	{
		totals.files += set->markedCount();
		totals.bytes += set->markedCount() * set->set().fileSize();
	}
	return totals;
}

std::vector<DuplicatesToDelete> CDuplicateSetsModel::duplicatesToDelete() const
{
	std::vector<DuplicatesToDelete> result;
	for (const auto& set : _sets)
	{
		if (set->markedCount() == 0)
			continue;

		DuplicatesToDelete& duplicates = result.emplace_back();
		const std::vector<CFileSystemObject>& files = set->set().files;
		for (size_t i = 0; i < files.size(); ++i)
			(set->isMarked(i) ? duplicates.filesToDelete : duplicates.filesToKeep).push_back(files[i]);
	}
	return result;
}

void CDuplicateSetsModel::sort(const int column, const Qt::SortOrder order)
{
	// -1: the view's header shows no sort indicator
	if (column < 0 || column >= NumberOfColumns)
		return;

	emit layoutAboutToBeChanged({}, QAbstractItemModel::VerticalSortHint);

	const QModelIndexList oldIndexes = persistentIndexList();
	std::vector<const CMarkedDuplicateSet*> indexedSets;
	indexedSets.reserve(static_cast<size_t>(oldIndexes.size()));
	for (const QModelIndex& index : oldIndexes)
		indexedSets.push_back(&markedSetAt(index.row()));

	_sortColumn = static_cast<Column>(column);
	_sortOrder = order;
	std::ranges::stable_sort(_sets, [this](const auto& left, const auto& right) { return sortsBefore(*left, *right); });

	// One search per index: there are only a few, of the current and the selected row
	QModelIndexList newIndexes;
	newIndexes.reserve(oldIndexes.size());
	for (qsizetype i = 0; i < oldIndexes.size(); ++i)
	{
		const auto set = std::ranges::find(_sets, indexedSets[static_cast<size_t>(i)], [](const auto& listedSet) -> const CMarkedDuplicateSet* { return listedSet.get(); });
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
	case MarkedColumn:
	{
		const size_t markedCount = markedSetAt(index.row()).markedCount();
		return markedCount > 0 ? QVariant{ static_cast<qulonglong>(markedCount) } : QVariant{};
	}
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
	case MarkedColumn: return tr("Marked");
	case FileSizeColumn: return tr("Size");
	case BytesToFreeColumn: return tr("To free");
	case NumberOfColumns: break;
	}
	return {};
}

bool CDuplicateSetsModel::sortsBefore(const CMarkedDuplicateSet& left, const CMarkedDuplicateSet& right) const
{
	const CMarkedDuplicateSet& firstMarked = _sortOrder == Qt::AscendingOrder ? left : right;
	const CMarkedDuplicateSet& secondMarked = _sortOrder == Qt::AscendingOrder ? right : left;
	const DuplicateSet& first = firstMarked.set();
	const DuplicateSet& second = secondMarked.set();
	switch (_sortColumn)
	{
	case NameColumn: return NaturalSort::lessCaseInsensitive(first.files.front().fullName(), second.files.front().fullName());
	case CopiesColumn: return first.files.size() < second.files.size();
	case MarkedColumn: return firstMarked.markedCount() < secondMarked.markedCount();
	case FileSizeColumn: return first.fileSize() < second.fileSize();
	case BytesToFreeColumn: return first.bytesToFree() < second.bytesToFree();
	case NumberOfColumns: break;
	}

	assert_unconditional_r("Not a column to sort by");
	return false;
}
