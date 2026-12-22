#pragma once

#include "settings.h"


// Submodule includes
#include "ctuifields.h"


#include <utility>

// Turbo Vision's history ids are global: every dialog's are here, so that none are shared
enum FieldHistoryId : uchar
{
	findNameHistoryId = 1,
	findContentsHistoryId,
	findSearchInHistoryId,
	batchRenameNameMaskHistoryId,
	batchRenameExtensionMaskHistoryId,
	batchRenameFindHistoryId,
	batchRenameReplaceWithHistoryId,
	viewerFindHistoryId
};

// The history under the settings key of the GUI's field: the two front ends share it
[[nodiscard]] inline CTuiSavedFieldHistory savedFieldHistory(QString settingsKey, FieldHistoryId historyId)
{
	return CTuiSavedFieldHistory{ std::move(settingsKey), historyId, FIELD_HISTORY_MAX_ENTRIES };
}
