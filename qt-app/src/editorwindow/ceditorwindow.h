#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QMainWindow>
#include <QString>
RESTORE_COMPILER_WARNINGS

class TextFileEditor;

// The built-in editor's window: menus, title, the unsaved changes prompt on close, geometry persistence. Deletes itself on close.
// Parentless: a window with a parent stays above it.
class CEditorWindow final : public QMainWindow
{
public:
	CEditorWindow();

	// Reports a failure in a dialog parented to dialogParent; false when nothing was opened
	bool open(const QString& path, QWidget* dialogParent);
	[[nodiscard]] const QString& filePath() const;
	[[nodiscard]] TextFileEditor& editor() const noexcept { return *_editor; }

protected:
	void closeEvent(QCloseEvent* event) override;

private:
	TextFileEditor* const _editor;
	// Discarding leaves the text modified, and a closed window can receive another close: the prompt must not repeat
	bool _closeAccepted = false;
};
