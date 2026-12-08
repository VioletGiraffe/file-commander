#include "filelisttesthelpers.h"

#include "panel/filelistwidget/cfilelistinteraction.h"
#include "panel/filelistwidget/cfileflowview.h"
#include "panel/filelistwidget/filelistlook.h"
#include "panel/filelistwidget/model/cfilelistmodel.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QItemSelectionModel>
#include <QLineEdit>
#include <QScrollBar>
#include <QTest>
RESTORE_COMPILER_WARNINGS

#include <vector>

namespace {

constexpr int thumbnailSize = 64;

std::vector<CFileSystemObject> files(const int count)
{
	std::vector<CFileSystemObject> rows;
	for (int i = 0; i < count; ++i)
		rows.push_back(makeItem(File, QStringLiteral("f%1").arg(i, 3, 10, QChar('0')), "txt"));
	return rows;
}

// Beside the scroll bar, which is always shown
void resizeViewport(CFileFlowView& view, const int width, const int height)
{
	view.resize(width + view.width() - view.viewport()->width(), height + view.height() - view.viewport()->height());
}

// Tiles exactly as wide as the thumbnails at the narrowest. width, height: the viewport's.
void setUpView(CFileFlowView& view, CFileListInteraction& interaction, CFileListModel& model, const int width, const int height,
	const CFileFlowView::Arrangement arrangement = CFileFlowView::Arrangement::Tiles)
{
	FileListLook look;
	look.tileGap = 0;
	look.contentHMargin = 0;
	view.setLook(look);
	view.setArrangement(arrangement);
	view.setFrameShape(QFrame::NoFrame);
	view.setInteraction(interaction);
	view.setModel(&model);
	if (arrangement == CFileFlowView::Arrangement::Tiles)
		view.setIconSize({ thumbnailSize, thumbnailSize });
	view.show();
	REQUIRE(QTest::qWaitForWindowExposed(&view));
	resizeViewport(view, width, height);
	REQUIRE(view.viewport()->size() == QSize{ width, height });
}

// A viewport height that holds itemsPerColumn items of the brief view
int briefViewportHeight(const CFileFlowView& view, const int itemsPerColumn)
{
	return itemsPerColumn * view.gridSize().height() + view.gridSize().height() / 2;
}

int itemsInFirstColumn(const CFileFlowView& view, const CFileListModel& model)
{
	int items = 0;
	while (items < model.rowCount() && view.visualRect(model.index(items, 0)).left() == view.visualRect(model.index(0, 0)).left())
		++items;
	return items;
}

int columnCount(const CFileFlowView& view, const CFileListModel& model)
{
	int columns = 0;
	while (columns < model.rowCount() && view.visualRect(model.index(columns, 0)).top() == view.visualRect(model.index(0, 0)).top())
		++columns;
	return columns;
}

} // namespace

TEST_CASE("The thumbnail view's tiles fill its width and the arrow keys move by tile and by row of tiles", "[filelist][view][thumbnails]")
{
	CFileListModel model{ nullptr };
	model.sort(NameColumn, Qt::AscendingOrder);
	model.setRows(files(10), itemsFolder);

	CFileListInteraction interaction;
	CFileFlowView view;
	setUpView(view, interaction, model, 4 * thumbnailSize + 32, 600);

	REQUIRE(columnCount(view, model) == 4);
	// Within a pixel per column
	CHECK(view.viewport()->width() - 4 * view.gridSize().width() <= 4);

	const auto press = [&](const Qt::Key key) {
		QTest::keyClick(&view, key);
		return view.currentIndex().row();
	};
	view.selectionModel()->setCurrentIndex(model.index(0, 0), QItemSelectionModel::NoUpdate);

	CHECK(press(Qt::Key_Right) == 1);
	CHECK(press(Qt::Key_Down) == 5);
	CHECK(press(Qt::Key_Left) == 4);
	CHECK(press(Qt::Key_Up) == 0);
	CHECK(press(Qt::Key_Up) == 0);
	CHECK(press(Qt::Key_End) == 9);
	CHECK(press(Qt::Key_Right) == 9);
	CHECK(press(Qt::Key_Home) == 0);

	SECTION("Down from above the short last row goes to its last tile")
	{
		view.selectionModel()->setCurrentIndex(model.index(7, 0), QItemSelectionModel::NoUpdate);
		CHECK(press(Qt::Key_Down) == 9);
		CHECK(press(Qt::Key_Down) == 9);
	}

	SECTION("Shift with an arrow selects the tiles in between")
	{
		QTest::keyClick(&view, Qt::Key_Down, Qt::ShiftModifier);
		CHECK(view.currentIndex().row() == 4);
		CHECK(view.selectionModel()->selectedRows().size() == 5);
	}
}

TEST_CASE("The thumbnail view keeps the cursor's tile in place when a width change reflows the tiles", "[filelist][view][thumbnails]")
{
	CFileListModel model{ nullptr };
	model.sort(NameColumn, Qt::AscendingOrder);
	model.setRows(files(300), itemsFolder);

	CFileListInteraction interaction;
	CFileFlowView view;
	setUpView(view, interaction, model, 4 * thumbnailSize + 32, 400);

	const QModelIndex cursor = model.index(150, 0);
	view.selectionModel()->setCurrentIndex(cursor, QItemSelectionModel::NoUpdate);
	view.scrollTo(cursor, QAbstractItemView::PositionAtCenter);
	const int cursorTop = view.visualRect(cursor).top();
	REQUIRE(view.verticalScrollBar()->value() > 0);

	resizeViewport(view, 6 * thumbnailSize + 32, 400);
	REQUIRE(columnCount(view, model) == 6);
	CHECK(view.visualRect(cursor).top() == cursorTop);
}

TEST_CASE("The thumbnail view's rename editor holds the full name over the tile", "[filelist][view][thumbnails]")
{
	CFileListModel model{ nullptr };
	model.sort(NameColumn, Qt::AscendingOrder);
	model.setRows({ makeItem(File, "a", "txt"), makeItem(File, "b", "txt") }, itemsFolder);

	CFileListInteraction interaction;
	CFileFlowView view;
	setUpView(view, interaction, model, 4 * thumbnailSize + 32, 400);

	const QModelIndex edited = model.index(1, 0);
	static_cast<QAbstractItemView&>(view).edit(edited);
	auto* editor = qobject_cast<QLineEdit*>(view.indexWidget(edited));
	REQUIRE(editor);
	CHECK(editor->text() == "b.txt");
	CHECK(view.visualRect(edited).contains(editor->geometry()));
}

TEST_CASE("The brief view's arrow keys move by item down a column and by column across", "[filelist][view][brief]")
{
	CFileListModel model{ nullptr };
	model.sort(NameColumn, Qt::AscendingOrder);
	model.setRows(files(10), itemsFolder);

	CFileListInteraction interaction;
	CFileFlowView view;
	setUpView(view, interaction, model, 600, 400, CFileFlowView::Arrangement::Brief);
	resizeViewport(view, 600, briefViewportHeight(view, 4));
	REQUIRE(itemsInFirstColumn(view, model) == 4);

	const auto press = [&](const Qt::Key key) {
		QTest::keyClick(&view, key);
		return view.currentIndex().row();
	};
	view.selectionModel()->setCurrentIndex(model.index(0, 0), QItemSelectionModel::NoUpdate);

	CHECK(press(Qt::Key_Down) == 1);
	CHECK(press(Qt::Key_Right) == 5);
	CHECK(press(Qt::Key_Up) == 4);
	CHECK(press(Qt::Key_Left) == 0);
	CHECK(press(Qt::Key_Left) == 0);
	CHECK(press(Qt::Key_End) == 9);
	CHECK(press(Qt::Key_Down) == 9);
	CHECK(press(Qt::Key_Home) == 0);

	SECTION("Right from beside the short last column goes to its last item")
	{
		view.selectionModel()->setCurrentIndex(model.index(6, 0), QItemSelectionModel::NoUpdate);
		CHECK(press(Qt::Key_Right) == 9);
		CHECK(press(Qt::Key_Right) == 9);
	}
}

TEST_CASE("The brief view keeps the cursor's column in place when a height change reflows the columns", "[filelist][view][brief]")
{
	CFileListModel model{ nullptr };
	model.sort(NameColumn, Qt::AscendingOrder);
	model.setRows(files(300), itemsFolder);

	CFileListInteraction interaction;
	CFileFlowView view;
	setUpView(view, interaction, model, 600, 400, CFileFlowView::Arrangement::Brief);
	resizeViewport(view, 600, briefViewportHeight(view, 10));

	const QModelIndex cursor = model.index(150, 0);
	view.selectionModel()->setCurrentIndex(cursor, QItemSelectionModel::NoUpdate);
	view.scrollTo(cursor, QAbstractItemView::PositionAtCenter);
	const int cursorLeft = view.visualRect(cursor).left();
	REQUIRE(view.horizontalScrollBar()->value() > 0);

	resizeViewport(view, 600, briefViewportHeight(view, 7));
	REQUIRE(itemsInFirstColumn(view, model) == 7);
	CHECK(view.visualRect(cursor).left() == cursorLeft);
}
