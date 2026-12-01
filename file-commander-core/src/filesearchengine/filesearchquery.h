#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

class CPanel;

struct FileSearchQuery
{
	enum class ItemType { Any, Files, Folders }; // A bundle counts as a file

	QStringList roots; // Absolute: folders to search through, or single files to examine
	// Name filters (see FileNameFilter), matched ignoring case.
	// A folder below the roots that matches one of them is skipped with its contents.
	QStringList excludedFolders;
	QStringList nameFilters; // See FileNameFilter
	bool nameCaseSensitive = false;
	ItemType itemType = ItemType::Any; // Folders are searched through whichever type is reported
	QString contents; // Empty leaves the contents unexamined
	bool contentsCaseSensitive = false;
	bool contentsWholeWords = false;
	bool contentsIsRegex = false;
};

// The filters in the text of a search dialog's name field: see splitNameFilterField().
// Without partial match a filter matches the whole name, and a '^' or '$' typed in it is a literal character.
[[nodiscard]] QStringList nameFiltersFromSearchField(const QString& fieldText, bool partialMatch);

// The filters in the text of a search dialog's "Exclude folders" field: those of the name field without partial match
[[nodiscard]] QStringList excludedFolderFiltersFromSearchField(const QString& fieldText);

// The paths in the text of a search dialog's "Search in" field, separated by "; ".
// Each is typed path text, resolved against baseDir: see resolveUserPath().
[[nodiscard]] QStringList rootsFromSearchInField(const QString& fieldText, const QString& baseDir);

// The folder the results of a search are listed in: see deepestFolderHolding().
// Reads the disk for each root: typed text does not tell a folder from a file.
[[nodiscard]] QString listedFolderOfSearch(const QStringList& roots);

// A "Search in" field's text for the panel: its selected items, or with nothing selected its folder
[[nodiscard]] QString searchInFieldTextFor(const CPanel& panel);

// False for a "Search in" text of several paths: it comes from a selection, and is rarely searched again
[[nodiscard]] bool searchInFieldTextBelongsInHistory(const QString& fieldText);
