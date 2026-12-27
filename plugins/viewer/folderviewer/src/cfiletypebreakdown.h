#pragma once

#include "foldersummary.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <array>

class QLabel;

// A bar of the file categories' shares of a folder's direct files by size, with a legend below it
class CFileTypeBreakdown final : public QWidget
{
public:
	using Categories = std::array<FolderSummary::CategoryTotals, FileCategoryCount>;

	explicit CFileTypeBreakdown(QWidget* parent = nullptr);

	void setCategories(const Categories& categories);

protected:
	void changeEvent(QEvent* event) override;
	void paintEvent(QPaintEvent* event) override;

private:
	void updateLegend();

private:
	Categories _categories{};
	QLabel* _legend = nullptr;
};
