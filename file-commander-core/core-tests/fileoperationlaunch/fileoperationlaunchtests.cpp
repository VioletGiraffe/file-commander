// WP10C: the UI-side launch boundary - the preserved destination-intent heuristic, the confirmation-field
// prefill, request construction and validation, and the platform deletion-backend selection.

#include "fileoperationlaunch.h"
#include "link_helpers.hpp" // test-utils


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "paths/pathsyntax.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringBuilder>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

namespace
{

void makeFile(const QString& path)
{
	QFile file{ path };
	REQUIRE(file.open(QFile::WriteOnly));
	REQUIRE(file.write("x") == 1);
}

std::vector<CEntryPath> entryPaths(const QStringList& paths)
{
	std::vector<CEntryPath> entries;
	for (const QString& path : paths)
	{
		auto entry = parseOperationPath(path);
		REQUIRE(entry);
		entries.push_back(std::move(*entry));
	}
	return entries;
}

QStringList valuesOf(const std::vector<CEntryPath>& paths)
{
	QStringList values;
	for (const CEntryPath& path : paths)
		values.push_back(path.value());
	return values;
}

} // namespace

TEST_CASE("launch: destination-intent heuristic", "[fileoperationlaunch]")
{
	QTemporaryDir tempDir;
	REQUIRE(tempDir.isValid());
	const QString base = tempDir.path();

	makeFile(base % "/a.txt");
	makeFile(base % "/b.txt");
	REQUIRE(QDir{}.mkpath(base % "/sub"));
	REQUIRE(QDir{}.mkpath(base % "/existingDir"));

	using enum DestinationIntent;

	SECTION("multiple sources always map into the destination directory")
	{
		CHECK(transferDestinationIntent({ base % "/a.txt", base % "/b.txt" }, base % "/existingDir") == IntoDirectory);
	}

	SECTION("a single directory source maps into the destination directory")
	{
		CHECK(transferDestinationIntent({ base % "/sub" }, base % "/existingDir") == IntoDirectory);
	}

	SECTION("a single file with a destination that already exists as a directory maps into it")
	{
		CHECK(transferDestinationIntent({ base % "/a.txt" }, base % "/existingDir") == IntoDirectory);
	}

	SECTION("a single file with an absent destination is an exact target")
	{
		CHECK(transferDestinationIntent({ base % "/a.txt" }, base % "/renamed.txt") == ExactEntry);
	}

	SECTION("a trailing forward slash makes an absent destination a directory target")
	{
		CHECK(transferDestinationIntent({ base % "/a.txt" }, base % "/new/deep/") == IntoDirectory);
	}

	SECTION("a trailing backslash follows the host platform's path syntax")
	{
#ifdef _WIN32
		CHECK(transferDestinationIntent({ base % "/a.txt" }, base % "/new/deep\\") == IntoDirectory);
#else
		CHECK(transferDestinationIntent({ base % "/a.txt" }, base % "/new/deep\\") == ExactEntry);
#endif
	}

	SECTION("a single file with a destination that exists as a file is an exact target")
	{
		CHECK(transferDestinationIntent({ base % "/a.txt" }, base % "/b.txt") == ExactEntry);
	}

#ifdef _WIN32
	SECTION("a trailing dot is part of the destination name")
	{
		// Win32 path normalization would read "existingDir." as "existingDir"
		CHECK(transferDestinationIntent({ base % "/a.txt" }, base % "/existingDir.") == ExactEntry);
	}
#endif
}

TEST_CASE("launch: confirmation-field prefill", "[fileoperationlaunch]")
{
	QTemporaryDir tempDir;
	REQUIRE(tempDir.isValid());
	const QString base = tempDir.path();

	makeFile(base % "/a.txt");
	REQUIRE(QDir{}.mkpath(base % "/sub"));
	const QString destDir = base % "/dest";

	SECTION("a one-file copy prefills the exact target path")
	{
		const QString prefilled = prefillTransferDestination(TransferKind::Copy, { base % "/a.txt" }, destDir);
		CHECK(QDir{ prefilled }.dirName() == QStringLiteral("a.txt"));
		CHECK(QFileInfo{ prefilled }.dir().absolutePath() == QDir{ destDir }.absolutePath());
	}

	SECTION("a one-file move prefills the directory")
	{
		CHECK(prefillTransferDestination(TransferKind::Move, { base % "/a.txt" }, destDir) == destDir);
	}

	SECTION("a single directory prefills the directory even for copy")
	{
		CHECK(prefillTransferDestination(TransferKind::Copy, { base % "/sub" }, destDir) == destDir);
	}

	SECTION("multiple sources prefill the directory")
	{
		CHECK(prefillTransferDestination(TransferKind::Copy, { base % "/a.txt", base % "/sub" }, destDir) == destDir);
	}
}

TEST_CASE("launch: request construction chooses the intent once", "[fileoperationlaunch]")
{
	QTemporaryDir tempDir;
	REQUIRE(tempDir.isValid());
	const QString base = tempDir.path();

	makeFile(base % "/a.txt");
	makeFile(base % "/b.txt");
	REQUIRE(QDir{}.mkpath(base % "/existingDir"));

	SECTION("a file into an existing directory becomes an IntoDirectory request")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, base % "/existingDir", base);
		REQUIRE(request.has_value());
		CHECK(request->kind == TransferKind::Copy);
		CHECK(request->destination.intent == DestinationIntent::IntoDirectory);
		REQUIRE(request->sources.size() == 1);
	}

	SECTION("a file to an absent name becomes an ExactEntry request")
	{
		const auto request = makeUiTransferRequest(TransferKind::Move, { base % "/a.txt" }, base % "/moved.txt", base);
		REQUIRE(request.has_value());
		CHECK(request->destination.intent == DestinationIntent::ExactEntry);
	}

	SECTION("a copy keeps its links unless told to copy what they point to")
	{
		const auto keeping = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, base % "/existingDir", base);
		REQUIRE(keeping.has_value());
		CHECK(keeping->linkMode == LinkTransferMode::CopyLinks);

		const auto following = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, base % "/existingDir", base, LinkTransferMode::CopyTargets);
		REQUIRE(following.has_value());
		CHECK(following->linkMode == LinkTransferMode::CopyTargets);
	}

	SECTION("a trailing separator preserves IntoDirectory intent through request parsing")
	{
		const QString destination = base % "/new/deep/";
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, destination, base);
		REQUIRE(request.has_value());
		CHECK(request->destination.intent == DestinationIntent::IntoDirectory);

		const auto intents = rootTransferIntents(*request);
		REQUIRE(intents.size() == 1);
		CHECK(intents.front().proposedDestination.value() == QDir::cleanPath(destination % "a.txt"));
	}

	SECTION("multiple sources are always IntoDirectory, never ExactEntry")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt", base % "/b.txt" }, base % "/existingDir", base);
		REQUIRE(request.has_value());
		CHECK(request->destination.intent == DestinationIntent::IntoDirectory);
		CHECK(request->sources.size() == 2);
	}

	SECTION("the synthetic parent entry is filtered before request creation")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt", QStringLiteral("..") }, base % "/existingDir", base);
		REQUIRE(request.has_value());
		CHECK(request->sources.size() == 1); // Only a.txt survives
	}

	SECTION("a selection reduced to nothing fails before request creation")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { QStringLiteral("..") }, base % "/existingDir", base);
		REQUIRE(!request.has_value());
		CHECK(request.error() == RequestValidationError::NoSources);
	}

	SECTION("a relative source path is rejected")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { QStringLiteral("relative/path.txt") }, base % "/existingDir", base);
		REQUIRE(!request.has_value());
		CHECK(request.error() == RequestValidationError::InvalidPath);
	}

	SECTION("a filesystem root is rejected as a source")
	{
#ifdef _WIN32
		const QString root = QStringLiteral("C:/");
#else
		const QString root = QStringLiteral("/");
#endif
		const auto request = makeUiTransferRequest(TransferKind::Copy, { root }, base % "/existingDir", base);
		REQUIRE(!request.has_value());
		CHECK(request.error() == RequestValidationError::RootSource);
	}

	SECTION("a destination inside a selected source is rejected before launch")
	{
		REQUIRE(QDir{}.mkpath(base % "/source"));
		const auto request = makeUiTransferRequest(TransferKind::Move, { base % "/source" }, base % "/source/child", base);
		REQUIRE(!request.has_value());
		CHECK(request.error() == RequestValidationError::DestinationInsideSource);
		CHECK(!QFileInfo::exists(base % "/source/child"));
	}
}

TEST_CASE("launch: the destination is typed path text", "[fileoperationlaunch]")
{
	QTemporaryDir tempDir;
	REQUIRE(tempDir.isValid());
	const QString base = tempDir.path();

	makeFile(base % "/a.txt");
	REQUIRE(QDir{}.mkpath(base % "/existingDir"));
	REQUIRE(QDir{}.mkpath(base % "/dest"));
	const QString destinationFolder = base % "/dest";

	SECTION("a relative destination resolves against the destination folder")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, QStringLiteral("../renamed.txt"), destinationFolder);
		REQUIRE(request.has_value());
		CHECK(request->destination.intent == DestinationIntent::ExactEntry);
		CHECK(request->destination.path.value() == normalizedAbsolutePath(QString{ base % "/renamed.txt" }));
	}

	SECTION("a relative existing directory is a directory target")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, QStringLiteral("../existingDir"), destinationFolder);
		REQUIRE(request.has_value());
		CHECK(request->destination.intent == DestinationIntent::IntoDirectory);
	}

	SECTION("a typed trailing separator still means into the folder")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, QStringLiteral("new/"), destinationFolder);
		REQUIRE(request.has_value());
		CHECK(request->destination.intent == DestinationIntent::IntoDirectory);
		CHECK(request->destination.path.value() == normalizedAbsolutePath(QString{ destinationFolder % "/new" }));
	}

	SECTION("an environment variable expands")
	{
		qputenv("FC_LAUNCH_TEST_DIR", base.toUtf8());
#ifdef _WIN32
		const QString text = QStringLiteral("%FC_LAUNCH_TEST_DIR%/existingDir");
#else
		const QString text = QStringLiteral("$FC_LAUNCH_TEST_DIR/existingDir");
#endif
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, text, destinationFolder);
		qunsetenv("FC_LAUNCH_TEST_DIR");
		REQUIRE(request.has_value());
		CHECK(request->destination.intent == DestinationIntent::IntoDirectory);
		CHECK(request->destination.path.value() == normalizedAbsolutePath(QString{ base % "/existingDir" }));
	}

#ifdef _WIN32
	SECTION("a drive letter alone is that drive's root")
	{
		const QString drive = base.left(2);
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, drive, destinationFolder);
		REQUIRE(request.has_value());
		CHECK(request->destination.intent == DestinationIntent::IntoDirectory);
		CHECK(request->destination.path.value() == QString{ drive.toUpper() % '/' });
	}
#endif

	SECTION("text that resolves to nothing is rejected")
	{
		const auto request = makeUiTransferRequest(TransferKind::Copy, { base % "/a.txt" }, QString{}, destinationFolder);
		REQUIRE_FALSE(request.has_value());
		CHECK(request.error() == RequestValidationError::InvalidPath);
	}
}

TEST_CASE("launch: an item a selected folder includes leaves the selection", "[fileoperationlaunch]")
{
	QTemporaryDir tempDir;
	REQUIRE(tempDir.isValid());
	const QString base = tempDir.path();

	REQUIRE(QDir{}.mkpath(base % "/a/b"));
	makeFile(base % "/a/x.txt");
	makeFile(base % "/a/b/c.txt");
	makeFile(base % "/other.txt");

	using enum FolderLinks;

	SECTION("items below a selected folder leave and the rest keep their order")
	{
		const auto kept = withoutItemsCoveredByOthers(entryPaths({ base % "/a/x.txt", base % "/a", base % "/other.txt", base % "/a/b/c.txt", base % "/a/b" }), NotFollowed);
		CHECK(valuesOf(kept) == QStringList{ base % "/a", base % "/other.txt" });
	}

	SECTION("an item below an unreadable folder stays")
	{
		CHECK(withoutItemsCoveredByOthers(entryPaths({ base % "/a", base % "/a/missing/f.txt" }), NotFollowed).size() == 2);
	}

	SECTION("panel items")
	{
		const auto kept = withoutItemsCoveredByOthers({ CFileSystemObject{ base % "/a/b/c.txt" }, CFileSystemObject{ base % "/a" } }, NotFollowed);
		REQUIRE(kept.size() == 1);
		CHECK(kept.front().fullName() == QStringLiteral("a"));
	}
}

TEST_CASE("launch: an item reached through a folder link leaves the selection only when links are followed", "[fileoperationlaunch]")
{
	QTemporaryDir tempDir;
	REQUIRE(tempDir.isValid());
	const QString base = tempDir.path();
	if (filesystemHasNoLinks(base))
	{
		WARN("This filesystem has no links: test skipped");
		return;
	}

	REQUIRE(QDir{}.mkpath(base % "/a"));
	REQUIRE(QDir{}.mkpath(base % "/target"));
	REQUIRE(QDir{}.mkpath(base % "/dest"));
	makeFile(base % "/a/x.txt");
	makeFile(base % "/target/t.txt");
	REQUIRE(createDirectoryLink(base % "/target", base % "/a/lnk"));

	using enum FolderLinks;

	SECTION("an item reached through a folder link stays unless links are followed")
	{
		const auto selection = entryPaths({ base % "/a", base % "/a/lnk/t.txt" });
		CHECK(withoutItemsCoveredByOthers(selection, NotFollowed).size() == 2);
		CHECK(valuesOf(withoutItemsCoveredByOthers(selection, Followed)) == QStringList{ base % "/a" });
	}

	SECTION("a selected folder link includes its items only when links are followed")
	{
		const auto selection = entryPaths({ base % "/a/lnk", base % "/a/lnk/t.txt" });
		CHECK(withoutItemsCoveredByOthers(selection, NotFollowed).size() == 2);
		CHECK(valuesOf(withoutItemsCoveredByOthers(selection, Followed)) == QStringList{ base % "/a/lnk" });
	}

	SECTION("a transfer request follows links only when it copies their targets")
	{
		const QStringList selection{ base % "/a", base % "/a/lnk/t.txt", base % "/a/x.txt" };

		const auto move = makeUiTransferRequest(TransferKind::Move, selection, base % "/dest", base);
		REQUIRE(move.has_value());
		CHECK(valuesOf(move->sources) == QStringList{ base % "/a", base % "/a/lnk/t.txt" });

		const auto copy = makeUiTransferRequest(TransferKind::Copy, selection, base % "/dest", base, LinkTransferMode::CopyTargets);
		REQUIRE(copy.has_value());
		CHECK(valuesOf(copy->sources) == QStringList{ base % "/a" });
	}
}

TEST_CASE("launch: deletion backend selection", "[fileoperationlaunch]")
{
	SECTION("trash")
	{
#if defined _WIN32 || defined __APPLE__
		CHECK(deletionBackendFor(true, DesktopShellUse::Allowed) == DeletionBackend::NativeShellTrash);
#else
		CHECK(deletionBackendFor(true, DesktopShellUse::Allowed) == DeletionBackend::QtTrash);
#endif
		CHECK(deletionBackendFor(true, DesktopShellUse::Never) == DeletionBackend::QtTrash);
	}

	SECTION("permanent deletion")
	{
#ifdef _WIN32
		CHECK(deletionBackendFor(false, DesktopShellUse::Allowed) == DeletionBackend::NativeShellPermanent);
#else
		CHECK(deletionBackendFor(false, DesktopShellUse::Allowed) == DeletionBackend::InternalJob);
#endif
		CHECK(deletionBackendFor(false, DesktopShellUse::Never) == DeletionBackend::InternalJob);
	}
}
