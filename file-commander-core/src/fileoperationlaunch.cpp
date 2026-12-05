#include "fileoperationlaunch.h"

#include "filesystemhelperfunctions.h"
#include "settings.h"


// Submodule includes
#include "directoryscan/directoryscanner.h"
#include "directoryscan/thinioqstring.h"
#include "fileoperations/centrypath.h"
#include "paths/pathsyntax.h"


DISABLE_COMPILER_WARNINGS
#include <QHash>
#include <QSet>
#include <QSettings>
RESTORE_COMPILER_WARNINGS

#include <optional>

namespace
{

bool hasTrailingPathSeparator(const QString& path)
{
	if (path.endsWith(QLatin1Char('/')))
		return true;
#ifdef _WIN32
	return path.endsWith(QLatin1Char('\\'));
#else
	return false;
#endif
}

// Links followed. Empty when there is no readable entry, and for a path that is not absolute.
std::optional<thin_io::entry_kind> followedEntryKind(const QString& path)
{
	if (absoluteRootLength(path) == 0)
		return {};

	const auto entry = getDirectoryEntry(withoutTrailingSeparator(path));
	if (!entry)
		return {};

	return followedStatus(*entry).attributes.kind;
}

bool isFile(const QString& path)
{
	return followedEntryKind(path) == thin_io::entry_kind::regular_file;
}

std::optional<CEntryPath> nearestSelectedFolderAbove(const CEntryPath& path, const QSet<QString>& selectedPaths)
{
	for (CEntryPath folder = path; !folder.isRoot();)
	{
		folder = folder.parent();
		if (selectedPaths.contains(folder.value()))
			return folder;
	}
	return {};
}

// Per element of paths; an element without a path is never covered
std::vector<bool> coveredByOthers(const std::vector<std::optional<CEntryPath>>& paths, const FolderLinks folderLinks)
{
	std::vector<bool> covered(paths.size(), false);

	QSet<QString> selectedPaths;
	for (const auto& path : paths)
	{
		if (path)
			selectedPaths.insert(path->value());
	}

	QHash<QString, bool> linkOrUnreadableByPath; // Items below one folder share the folders above them
	const auto isLinkOrUnreadable = [&](const CEntryPath& folder) {
		auto cached = linkOrUnreadableByPath.find(folder.value());
		if (cached == linkOrUnreadableByPath.end())
		{
			const auto entry = getDirectoryEntry(folder.value());
			cached = linkOrUnreadableByPath.insert(folder.value(), !entry || entry->attributes.is_link);
		}
		return *cached;
	};

	for (size_t i = 0; i < paths.size(); ++i)
	{
		if (!paths[i])
			continue;

		const auto selectedFolder = nearestSelectedFolderAbove(*paths[i], selectedPaths);
		if (!selectedFolder)
			continue;

		// From the item's parent up to the selected folder, both included
		const auto linkOrUnreadableOnTheWay = [&] {
			for (CEntryPath folder = paths[i]->parent();; folder = folder.parent())
			{
				if (isLinkOrUnreadable(folder))
					return true;
				if (folder == *selectedFolder)
					return false;
			}
		};
		covered[i] = folderLinks == FolderLinks::Followed || !linkOrUnreadableOnTheWay();
	}
	return covered;
}

template <typename T>
std::vector<T> withoutFlagged(std::vector<T> elements, const std::vector<bool>& flagged)
{
	std::vector<T> kept;
	kept.reserve(elements.size());
	for (size_t i = 0; i < elements.size(); ++i)
	{
		if (!flagged[i])
			kept.push_back(std::move(elements[i]));
	}
	return kept;
}

} // namespace

std::vector<CFileSystemObject> withoutItemsCoveredByOthers(std::vector<CFileSystemObject> items, const FolderLinks folderLinks)
{
	if (items.size() < 2)
		return items;

	std::vector<std::optional<CEntryPath>> paths;
	paths.reserve(items.size());
	for (const CFileSystemObject& item : items)
		paths.push_back(parseOperationPath(item.fullAbsolutePath()));

	return withoutFlagged(std::move(items), coveredByOthers(paths, folderLinks));
}

std::vector<CEntryPath> withoutItemsCoveredByOthers(std::vector<CEntryPath> paths, const FolderLinks folderLinks)
{
	if (paths.size() < 2)
		return paths;

	const std::vector<std::optional<CEntryPath>> optionalPaths(paths.begin(), paths.end());
	return withoutFlagged(std::move(paths), coveredByOthers(optionalPaths, folderLinks));
}

DestinationIntent transferDestinationIntent(const QStringList& rawSourcePaths, const QString& destinationText)
{
	using enum DestinationIntent;

	if (rawSourcePaths.size() != 1)
		return IntoDirectory;
	if (hasTrailingPathSeparator(destinationText))
		return IntoDirectory;

	// A single source that is not a file, links followed, always maps into the destination.
	if (!isFile(rawSourcePaths.front()))
		return IntoDirectory;

	// A single file: the edited destination is the exact target unless it already names a directory.
	return followedEntryKind(destinationText) == thin_io::entry_kind::directory ? IntoDirectory : ExactEntry;
}

QString prefillTransferDestination(const TransferKind kind, const QStringList& rawSourcePaths, const QString& destinationDirectory)
{
	if (kind != TransferKind::Copy || rawSourcePaths.size() != 1 || !isFile(rawSourcePaths.front()))
		return destinationDirectory;

	const auto source = parseOperationPath(rawSourcePaths.front());
	const auto destination = parseOperationPath(destinationDirectory);
	if (!source || !destination)
		return destinationDirectory;

	return destination->child(source->name()).value();
}

bool transferPromptShown(const TransferPrompt policy)
{
	return policy == TransferPrompt::Always || QSettings{}.value(KEY_OPERATIONS_ASK_FOR_COPY_MOVE_CONFIRMATION, OPERATIONS_ASK_FOR_COPY_MOVE_CONFIRMATION_DEFAULT).toBool();
}

std::expected<TransferRequest, RequestValidationError> makeUiTransferRequest(const TransferKind kind, const QStringList& rawSourcePaths,
	const QString& destinationText, const QString& destinationFolder, const LinkTransferMode linkMode)
{
	QString destination = resolveUserPath(destinationText, destinationFolder);
	// Resolution drops a trailing separator, and the intent heuristic reads one as "into this folder"
	if (!destination.isEmpty() && hasTrailingPathSeparator(destinationText) && !destination.endsWith(QLatin1Char('/')))
		destination += QLatin1Char('/');

	const DestinationIntent intent = transferDestinationIntent(rawSourcePaths, destination);
	auto request = makeTransferRequest(kind, rawSourcePaths, intent, destination, linkMode);
	if (request)
		request->sources = withoutItemsCoveredByOthers(std::move(request->sources), request->linkMode == LinkTransferMode::CopyTargets ? FolderLinks::Followed : FolderLinks::NotFollowed);
	return request;
}

DeletionBackend deletionBackendFor(const bool toTrash, const DesktopShellUse shellUse)
{
#if defined _WIN32 || defined __APPLE__
	constexpr bool shellHasTrash = true;
#else
	constexpr bool shellHasTrash = false;
#endif
#ifdef _WIN32
	constexpr bool shellDeletesPermanently = true;
#else
	constexpr bool shellDeletesPermanently = false;
#endif

	const bool shellAllowed = shellUse == DesktopShellUse::Allowed;
	if (toTrash)
		return shellHasTrash && shellAllowed ? DeletionBackend::NativeShellTrash : DeletionBackend::QtTrash;

	return shellDeletesPermanently && shellAllowed ? DeletionBackend::NativeShellPermanent : DeletionBackend::InternalJob;
}
