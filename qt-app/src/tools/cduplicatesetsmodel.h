#pragma once

#include "duplicatefinder/cduplicatefinder.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractTableModel>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <memory>
#include <vector>

// The sets that a duplicate search has found, one per row, sorted as they are added
class CDuplicateSetsModel final : public QAbstractTableModel
{
public:
	enum Column { NameColumn, CopiesColumn, FileSizeColumn, BytesToFreeColumn, NumberOfColumns };

	using QAbstractTableModel::QAbstractTableModel;

	// Every persistent index, the view's current row included, stays on its set
	void addSets(std::vector<DuplicateSet> sets);
	void clear();

	[[nodiscard]] const DuplicateSet& setAt(int row) const;
	[[nodiscard]] const DuplicateTotals& totals() const noexcept { return _totals; }
	// Of all sets, in the displayed order
	[[nodiscard]] QStringList filePaths() const;

	void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;

	[[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
	[[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
	[[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
	[[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
	[[nodiscard]] bool sortsBefore(const DuplicateSet& left, const DuplicateSet& right) const;

private:
	std::vector<std::unique_ptr<DuplicateSet>> _sets; // In the displayed order
	DuplicateTotals _totals;
	Column _sortColumn = BytesToFreeColumn;
	Qt::SortOrder _sortOrder = Qt::DescendingOrder;
};
