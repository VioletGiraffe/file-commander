#include "ctuisettingsdialog.h"
#include "ctuifilelist.h"

#include "settings.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "ctuidialogs.h"
#include "ctuifields.h"


#define Uses_TCheckBoxes
#define Uses_TDialog
#define Uses_TProgram
#define Uses_TSItem
DISABLE_COMPILER_WARNINGS
#include <tvision/tv.h>
#include <QSettings>
RESTORE_COMPILER_WARNINGS

namespace
{
enum PanelOption { RespectLastCursorPosition, ShowColumnSeparators };
}

bool editSettings()
{
	constexpr int width = 66, clusterLeft = 3, clusterRight = width - 3;
	constexpr int itemTextX = clusterLeft + 5; // TCheckBoxes draws " [ ] " before each item

	auto* dialog = new TDialog({ 0, 0, width, 13 }, "Settings");
	dialog->options |= ofCentered;
	dialog->insert(new CTuiTextView({ clusterLeft, 2, clusterRight, 3 }, { QStringLiteral("Panels") }));
	auto* const panelOptions = new TCheckBoxes({ clusterLeft, 3, clusterRight, 5 },
		new TSItem("Respect last known ~c~ursor position", new TSItem("Show ~l~ines between columns", nullptr)));
	dialog->insert(panelOptions);
	dialog->insert(new CTuiTextView({ clusterLeft, 6, clusterRight, 7 }, { QStringLiteral("Copy / move") }));
	auto* const copyMoveOptions = new TCheckBoxes({ clusterLeft, 7, clusterRight, 8 }, new TSItem("~A~sk for confirmation before copying or moving files", nullptr));
	dialog->insert(copyMoveOptions);
	dialog->insert(new CTuiTextView({ itemTextX, 8, clusterRight, 9 }, { QStringLiteral("Shift+F5 and Shift+F6 always ask") }));
	dialog->insert(new CTuiButton({ width / 2 - 13, 10, width / 2 - 1, 12 }, "OK", cmOK, bfDefault));
	dialog->insert(new CTuiButton({ width / 2 + 1, 10, width / 2 + 13, 12 }, "Cancel", cmCancel, bfNormal));

	QSettings settings;
	setChecked(panelOptions, {
		settings.value(KEY_INTERFACE_RESPECT_LAST_CURSOR_POS, INTERFACE_RESPECT_LAST_CURSOR_POS_DEFAULT).toBool(),
		settings.value(KEY_INTERFACE_SHOW_COLUMN_SEPARATORS, INTERFACE_SHOW_COLUMN_SEPARATORS_DEFAULT).toBool()
	});
	setChecked(copyMoveOptions, { settings.value(KEY_OPERATIONS_ASK_FOR_COPY_MOVE_CONFIRMATION, OPERATIONS_ASK_FOR_COPY_MOVE_CONFIRMATION_DEFAULT).toBool() });
	panelOptions->select();

	const ushort command = TProgram::application->execView(dialog);
	const bool respectLastCursorPosition = isChecked(panelOptions, RespectLastCursorPosition);
	const bool showColumnSeparators = isChecked(panelOptions, ShowColumnSeparators);
	const bool askForCopyMoveConfirmation = isChecked(copyMoveOptions, 0);
	TObject::destroy(dialog);

	if (command != cmOK)
		return false;

	settings.setValue(KEY_INTERFACE_RESPECT_LAST_CURSOR_POS, respectLastCursorPosition);
	settings.setValue(KEY_INTERFACE_SHOW_COLUMN_SEPARATORS, showColumnSeparators);
	settings.setValue(KEY_OPERATIONS_ASK_FOR_COPY_MOVE_CONFIRMATION, askForCopyMoveConfirmation);
	setFileListColumnSeparatorsShown(showColumnSeparators);
	return true;
}
