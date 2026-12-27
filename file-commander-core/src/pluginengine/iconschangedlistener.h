#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QtGlobal>
RESTORE_COMPILER_WARNINGS

#include <vector>

// Notified by CThumbnailProvider, and by the app's CIconProvider
struct IconsChangedListener {
	virtual ~IconsChangedListener() = default;

	// Objects whose icon is no longer what the last query returned: repaint their rows. Every listener hears about
	// all of them, including the ones it doesn't display.
	virtual void onIconsChanged(const std::vector<qulonglong>& objectHashes) = 0;
	// Every icon handed out so far is stale, so everything on screen has to be repainted.
	virtual void onAllIconsChanged() = 0;
};
