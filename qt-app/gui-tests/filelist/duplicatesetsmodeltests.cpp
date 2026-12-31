#include "tools/cduplicatesetsmodel.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "qtcore_helpers/qstring_helpers.hpp"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QAbstractItemModelTester>
#include <QPersistentModelIndex>
RESTORE_COMPILER_WARNINGS

#include <utility>
#include <vector>

using Model = CDuplicateSetsModel;

// The first file is named "name", the others are its copies in other folders
[[nodiscard]] static DuplicateSet duplicateSet(const QString& name, const uint64_t fileSize, const int fileCount)
{
	DuplicateSet set;
	for (int i = 0; i < fileCount; ++i)
		set.files.push_back(CFileSystemObject{ CFileSystemObjectProperties{ .fullPath = QSL("C:/%1/%2").arg(QString::number(i), name), .type = File, .exists = true, .size = fileSize } });
	return set;
}

[[nodiscard]] static std::vector<DuplicateSet> batchOf(DuplicateSet first, DuplicateSet second)
{
	std::vector<DuplicateSet> batch;
	batch.push_back(std::move(first));
	batch.push_back(std::move(second));
	return batch;
}

[[nodiscard]] static QStringList names(const Model& model)
{
	QStringList names;
	for (int row = 0; row < model.rowCount(); ++row)
		names.push_back(model.index(row, Model::NameColumn).data().toString());
	return names;
}

TEST_CASE("Duplicate sets model: sets are listed by the space they free and a current row stays on its set", "[duplicatesets]")
{
	Model model;
	QAbstractItemModelTester tester{ &model, QAbstractItemModelTester::FailureReportingMode::Fatal };

	model.addSets(batchOf(duplicateSet(QSL("b10"), 100, 2), duplicateSet(QSL("a"), 50, 4))); // 100 and 150 bytes to free
	CHECK(names(model) == QStringList{ QSL("a"), QSL("b10") });

	const QPersistentModelIndex current = model.index(1, Model::CopiesColumn);
	model.addSets(batchOf(duplicateSet(QSL("c"), 1000, 2), duplicateSet(QSL("b9"), 100, 2))); // b9 frees as much as b10
	CHECK(names(model) == QStringList{ QSL("c"), QSL("a"), QSL("b10"), QSL("b9") });
	CHECK(current.row() == 2);
	CHECK(current.column() == Model::CopiesColumn);

	SECTION("Sorted by name")
	{
		model.sort(Model::NameColumn, Qt::AscendingOrder);
		CHECK(names(model) == QStringList{ QSL("a"), QSL("b9"), QSL("b10"), QSL("c") });
		CHECK(current.row() == 2);
		CHECK(current.column() == Model::CopiesColumn);
	}
	SECTION("Sorted by the number of copies")
	{
		model.sort(Model::CopiesColumn, Qt::DescendingOrder);
		CHECK(names(model).front() == QSL("a"));
		CHECK(model.index(current.row(), Model::NameColumn).data() == QSL("b10"));

		model.addSets(batchOf(duplicateSet(QSL("d"), 1, 5), duplicateSet(QSL("e"), 1, 3)));
		CHECK(names(model).first(3) == QStringList{ QSL("d"), QSL("a"), QSL("e") });
	}
	SECTION("No sort column leaves the order as it is")
	{
		model.sort(-1);
		CHECK(names(model) == QStringList{ QSL("c"), QSL("a"), QSL("b10"), QSL("b9") });
	}
}

TEST_CASE("Duplicate sets model: totals and paths cover every set until the model is cleared", "[duplicatesets]")
{
	Model model;
	QAbstractItemModelTester tester{ &model, QAbstractItemModelTester::FailureReportingMode::Fatal };
	model.addSets(batchOf(duplicateSet(QSL("a"), 10, 2), duplicateSet(QSL("b"), 100, 3)));

	CHECK(model.totals().sets == 2);
	CHECK(model.totals().files == 5);
	CHECK(model.totals().bytesToFree == 210);
	CHECK(model.filePaths() == QStringList{ QSL("C:/0/b"), QSL("C:/1/b"), QSL("C:/2/b"), QSL("C:/0/a"), QSL("C:/1/a") });

	model.clear();
	CHECK(model.rowCount() == 0);
	CHECK(model.totals().files == 0);
	CHECK(model.filePaths().isEmpty());
}

TEST_CASE("Duplicate sets model: marks are counted and one file of a set stays unmarked", "[duplicatesets]")
{
	Model model;
	QAbstractItemModelTester tester{ &model, QAbstractItemModelTester::FailureReportingMode::Fatal };
	model.addSets(batchOf(duplicateSet(QSL("a"), 10, 2), duplicateSet(QSL("b"), 100, 3)));

	CHECK(model.duplicatesToDelete().empty());
	CHECK(model.setMarked(1, 1, true));
	CHECK_FALSE(model.setMarked(1, 0, true));
	CHECK(model.markedTotals().files == 1);
	CHECK(model.markedTotals().bytes == 10);
	CHECK_FALSE(model.index(0, Model::MarkedColumn).data().isValid());
	CHECK(model.index(1, Model::MarkedColumn).data().toInt() == 1);

	model.changeAllMarks(&CMarkedDuplicateSet::markAllButNewest);
	CHECK(model.markedTotals().files == 3);
	CHECK(model.markedTotals().bytes == 210);
	const std::vector<DuplicatesToDelete> duplicates = model.duplicatesToDelete();
	REQUIRE(duplicates.size() == 2);
	CHECK(duplicates[0].filesToKeep.size() == 1);
	CHECK(duplicates[0].filesToKeep[0].fullAbsolutePath() == QSL("C:/0/b"));
	CHECK(duplicates[0].filesToDelete.size() == 2);
}

TEST_CASE("Duplicate sets model: removing files removes the sets left with one and sorts the others again", "[duplicatesets]")
{
	Model model;
	QAbstractItemModelTester tester{ &model, QAbstractItemModelTester::FailureReportingMode::Fatal };
	model.addSets(batchOf(duplicateSet(QSL("a"), 100, 4), duplicateSet(QSL("b"), 100, 2)));
	model.addSets(batchOf(duplicateSet(QSL("c"), 75, 3), duplicateSet(QSL("d"), 10, 2)));
	REQUIRE(names(model) == QStringList{ QSL("a"), QSL("c"), QSL("b"), QSL("d") });
	const QPersistentModelIndex a = model.index(0, Model::NameColumn), b = model.index(2, Model::NameColumn);

	// Leaves a with 100 bytes to free, less than c's 150
	model.removeFiles({ QSL("C:/1/a"), QSL("C:/2/a"), QSL("C:/1/b"), QSL("C:/0/d"), QSL("C:/not listed") });
	CHECK(names(model) == QStringList{ QSL("c"), QSL("a") });
	CHECK(a.row() == 1);
	CHECK_FALSE(b.isValid());
	CHECK(model.totals().sets == 2);
	CHECK(model.totals().files == 5);
	CHECK(model.totals().bytesToFree == 250);

	model.removeFiles(model.filePaths().mid(0, 2) + QStringList{ QSL("C:/0/a") });
	CHECK(model.rowCount() == 0);
	CHECK(model.totals().sets == 0);
}
