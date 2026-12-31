#pragma once

#include "duplicatefinder/cduplicatedeletioncheck.h"
#include "duplicatefinder/cduplicatefinder.h"
#include "duplicatefinder/cmarkedduplicateset.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractTableModel>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <memory>
#include <stddef.h>
#include <stdint.h>
#include <vector>

// The sets that a duplicate search has found, one per row, sorted as they are added. Holds the marks on their files.
class CDuplicateSetsModel final : public QAbstractTableModel
{
public:
	enum Column { NameColumn, CopiesColumn, MarkedColumn, FileSizeColumn, BytesToFreeColumn, NumberOfColumns };

	struct MarkedTotals
	{
		uint64_t files = 0;
		uint64_t bytes = 0;
	};

	using QAbstractTableModel::QAbstractTableModel;

	// Every persistent index, the view's current row included, stays on its set
	void addSets(std::vector<DuplicateSet> sets);
	void clear();

	// Files that are gone, by path, never all files of a set. A set left with a single file is removed.
	void removeFiles(const QStringList& paths);

	[[nodiscard]] const DuplicateSet& setAt(int row) const { return markedSetAt(row).set(); }
	[[nodiscard]] const CMarkedDuplicateSet& markedSetAt(int row) const;
	[[nodiscard]] const DuplicateTotals& totals() const noexcept { return _totals; }
	// Of all sets, in the displayed order
	[[nodiscard]] QStringList filePaths() const;

	// See CMarkedDuplicateSet::setMarked()
	[[nodiscard]] bool setMarked(int row, size_t fileIndex, bool marked);
	// Calls changeMarks for every set
	void changeAllMarks(const std::function<void (CMarkedDuplicateSet& set)>& changeMarks);
	[[nodiscard]] MarkedTotals markedTotals() const;
	// The sets with marked files
	[[nodiscard]] std::vector<DuplicatesToDelete> duplicatesToDelete() const;

	void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;

	[[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
	[[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
	[[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
	[[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
	[[nodiscard]] bool sortsBefore(const CMarkedDuplicateSet& left, const CMarkedDuplicateSet& right) const;

private:
	// In the displayed order. A changed mark does not move its set, so the order by marked files can be out of date.
	std::vector<std::unique_ptr<CMarkedDuplicateSet>> _sets;
	DuplicateTotals _totals;
	Column _sortColumn = BytesToFreeColumn;
	Qt::SortOrder _sortOrder = Qt::DescendingOrder;
};
