#pragma once

#include "ifilelistview.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QListView>
#include <QTreeView>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <vector>

class CFileListDelegateBase;
class QFocusEvent;
class QKeyEvent;
class QMouseEvent;
class QPaintEvent;

// What the views of a panel's file list share: their input goes to the panel's CFileListInteraction; the active panel's look; the cursor's glow.
// QtView: QTreeView or QListView, the instantiations in the .cpp.
template <class QtView>
class CFileListViewBase : public QtView, public IFileListView
{
public:
	explicit CFileListViewBase(QWidget* parent);

	[[nodiscard]] QAbstractItemView& itemView() override;
	void setInteraction(CFileListInteraction& interaction) override;
	bool editItem(const QModelIndex& index, QAbstractItemView::EditTrigger trigger, QEvent* event) override;
	[[nodiscard]] bool editingInProgress() const override;
	[[nodiscard]] ScrollPosition scrollPosition() const override;
	bool restoreScrollPosition(const ScrollPosition& position) override;
	void callAfterNextPaint(std::function<void()> callback) override;
	// Changes the items' geometry: lays the items out again
	void setLook(const FileListLook& look) override;
	void setShownAsActivePanel(bool active) override;
	[[nodiscard]] bool shownAsActivePanel() const;

protected:
	[[nodiscard]] virtual CFileListDelegateBase& fileListDelegate() const = 0;
	// The part of the item that its selection or cursor fill covers, in viewport coordinates
	[[nodiscard]] virtual QRect itemFillRect(const QModelIndex& index) const = 0;
	// Vertical unless overridden
	[[nodiscard]] virtual Qt::Orientation scrollOrientation() const;
	// Under the items. Only called while painting.
	virtual void paintUnderItems(const QRect& area);
	// Runs a drag of the selected items; returns when the drop or cancellation ends it. QtView::startDrag() unless overridden.
	virtual void execDrag(Qt::DropActions supportedActions);

	void mousePressEvent(QMouseEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void mouseReleaseEvent(QMouseEvent* event) override;
	void startDrag(Qt::DropActions supportedActions) override;
	void keyPressEvent(QKeyEvent* event) override;
	void keyReleaseEvent(QKeyEvent* event) override;
	void focusInEvent(QFocusEvent* event) override;
	void focusOutEvent(QFocusEvent* event) override;
	bool focusNextPrevChild(bool next) override;

	// Edits the item's name, whichever column index is in
	bool edit(const QModelIndex& index, QAbstractItemView::EditTrigger trigger, QEvent* event) override;

	void currentChanged(const QModelIndex& current, const QModelIndex& previous) override;
	void paintEvent(QPaintEvent* event) override;

private:
	// Sets the palette's Base: the look's active background in the active panel, inherited otherwise
	void updateBackground();
	// Around the active panel's bar cursor. Only called while painting.
	void paintCursorGlow();
	// The item's fill, extended by the cursor's glow
	[[nodiscard]] QRect cursorUpdateRect(const QModelIndex& index) const;

private:
	CFileListInteraction* _interaction = nullptr;
	std::vector<std::function<void()>> _afterNextPaint;
	bool _shownAsActivePanel = false;
};

extern template class CFileListViewBase<QTreeView>;
extern template class CFileListViewBase<QListView>;
