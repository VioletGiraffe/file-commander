#include "batchrename/cbatchrenamesession.h"

#include "temptree.h"


// Submodule includes
#include "qtcore_helpers/catch_qt.hpp"
#include "qtcore_helpers/qstring_helpers.hpp"


DISABLE_COMPILER_WARNINGS
#include <QDateTime>
#include <QFile>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <functional>
#include <initializer_list>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using Session = CBatchRenameSession;

namespace {

[[nodiscard]] std::vector<CFileSystemObject> itemsAt(const QStringList& paths)
{
	std::vector<CFileSystemObject> items;
	for (const QString& path : paths)
		items.emplace_back(path);
	return items;
}

[[nodiscard]] BatchRenameRules nameMask(const QString& mask)
{
	BatchRenameRules rules;
	rules.nameMask = mask;
	return rules;
}

const auto always = [] { return true; };

// A step run on this thread
std::vector<std::pair<QString, QString>> runStep(Session& session, const Session::Step step, const std::function<bool()>& shouldContinue)
{
	const std::vector<BatchRenameItem> items = session.startStep(step);
	return session.finishStep(batchRename(items, shouldContinue));
}

// Polls the run as the UI does. A timeout here means the renaming never ended.
[[nodiscard]] bool finishesInTime(CBatchRenameRun& renaming)
{
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 10 };
	while (!renaming.finished())
	{
		if (std::chrono::steady_clock::now() > deadline)
			return false;
		std::this_thread::yield();
	}
	return true;
}

} // namespace

TEST_CASE("Batch rename session - the default rules change nothing and leave nothing to apply", "[batchrename]")
{
	TempTree tree;
	const Session session{ itemsAt({ tree.makeFile(QSL("a.txt")), tree.makeDir(QSL("folder.v2")) }) };

	REQUIRE(session.rows().size() == 2);
	for (const Session::Row& row : session.rows())
	{
		CHECK(row.newName == row.path.name());
		CHECK(row.state == Session::PreviewState::Unchanged);
		CHECK(Session::statusOf(row).tone == Session::Tone::Dimmed);
	}
	CHECK_FALSE(session.canRun(Session::Step::Apply));
	CHECK_FALSE(session.canRun(Session::Step::Undo));
}

TEST_CASE("Batch rename session - new names follow the rules; the counter follows the items' order", "[batchrename]")
{
	TempTree tree;
	const QString b = tree.makeFile(QSL("b.txt"));
	const QString a = tree.makeFile(QSL("a.txt"));
	Session session{ itemsAt({ b, a }) };

	session.setRules(nameMask(QSL("item[C]")));
	CHECK(session.rows()[0].newName == QSL("item1.txt"));
	CHECK(session.rows()[1].newName == QSL("item2.txt"));
	CHECK(session.rows()[0].state == Session::PreviewState::Renamable);
	CHECK(Session::statusOf(session.rows()[0]).text.isEmpty());
	CHECK(session.canRun(Session::Step::Apply));
	CHECK(session.pathsRenamedBy(Session::Step::Apply) == QStringList{ b, a });
}

TEST_CASE("Batch rename session - an invalid or shared new name blocks the batch", "[batchrename]")
{
	TempTree tree;
	Session session{ itemsAt({ tree.makeFile(QSL("a.txt")), tree.makeFile(QSL("b.txt")) }) };

	SECTION("Two items getting the same name")
	{
		session.setRules(nameMask(QSL("same")));
		for (const Session::Row& row : session.rows())
		{
			CHECK(row.state == Session::PreviewState::NameTaken);
			CHECK(Session::statusOf(row).tone == Session::Tone::Error);
		}
		CHECK_FALSE(session.canRun(Session::Step::Apply));
	}

	SECTION("A name that is not a usable entry name")
	{
		session.setRules(nameMask(QSL("a/[N]")));
		CHECK(session.rows()[0].state == Session::PreviewState::InvalidName);
		CHECK(session.rows()[0].nameRejection != NameRejection::None);
		CHECK_FALSE(Session::statusOf(session.rows()[0]).text.isEmpty());
		CHECK_FALSE(session.canRun(Session::Step::Apply));
	}

	SECTION("A find regex that does not compile")
	{
		BatchRenameRules rules = nameMask(QSL("[N]2"));
		rules.find = QSL("(");
		rules.findIsRegex = true;
		session.setRules(rules);
		CHECK_FALSE(session.findPatternError().isEmpty());
		CHECK_FALSE(session.canRun(Session::Step::Apply));
	}
}

#if defined(_WIN32) || defined(__APPLE__)
TEST_CASE("Batch rename session - names differing only in case are the same name where filesystems ignore case", "[batchrename]")
{
	TempTree tree;
	Session session{ itemsAt({ tree.makeFile(QSL("File.txt")), tree.makeFile(QSL("file2.txt")) }) };

	BatchRenameRules rules;
	rules.find = QSL("2");
	session.setRules(rules);
	CHECK(session.rows()[0].state == Session::PreviewState::Unchanged);
	CHECK(session.rows()[1].newName == QSL("file.txt"));
	CHECK(session.rows()[1].state == Session::PreviewState::NameTaken);
}
#endif

TEST_CASE("Batch rename session - applying renames the items and undo restores their names", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	const QString b = tree.makeFile(QSL("b.txt"));
	Session session{ itemsAt({ a, b }) };

	const QString aRenamed = tree.path(QSL("a_x.txt")), bRenamed = tree.path(QSL("b_x.txt"));
	using RenamedPaths = std::vector<std::pair<QString, QString>>;
	const auto pathOf = [](const QString& path) { return CFileSystemObject{ path }.fullAbsolutePath(); };

	session.setRules(nameMask(QSL("[N]_x")));
	const RenamedPaths applied = runStep(session, Session::Step::Apply, always);
	CHECK(applied == RenamedPaths{ { pathOf(a), pathOf(aRenamed) }, { pathOf(b), pathOf(bRenamed) } });
	CHECK(QFile::exists(tree.path(QSL("a_x.txt"))));
	CHECK(QFile::exists(tree.path(QSL("b_x.txt"))));
	CHECK_FALSE(QFile::exists(a));
	for (const Session::Row& row : session.rows())
	{
		CHECK(row.outcome == Session::Outcome::Renamed);
		CHECK(Session::statusOf(row).text == QSL("Renamed"));
	}
	CHECK(session.rows()[0].path.name() == QSL("a_x.txt"));
	CHECK(session.rows()[0].newName == QSL("a_x_x.txt")); // The rules again, on the new names
	CHECK_FALSE(session.canRun(Session::Step::Apply)); // Until the rules change
	REQUIRE(session.canRun(Session::Step::Undo));

	const RenamedPaths undone = runStep(session, Session::Step::Undo, always);
	CHECK(undone == RenamedPaths{ { pathOf(aRenamed), pathOf(a) }, { pathOf(bRenamed), pathOf(b) } });
	CHECK(QFile::exists(a));
	CHECK(QFile::exists(b));
	CHECK(session.rows()[0].path.name() == QSL("a.txt"));
	CHECK_FALSE(session.canRun(Session::Step::Undo));

	session.setRules(nameMask(QSL("[N]_y")));
	CHECK(session.rows()[0].outcome == Session::Outcome::None);
	CHECK(session.canRun(Session::Step::Apply));
}

TEST_CASE("Batch rename session - a renamed folder stays a folder and its name has no extension", "[batchrename]")
{
	TempTree tree;
	const QString folder = tree.makeDir(QSL("folder.v2"));
	Session session{ itemsAt({ folder }) };

	session.setRules(nameMask(QSL("[N]_x")));
	CHECK(session.pathsRenamedBy(Session::Step::Apply) == QStringList{ folder + '/' });
	using RenamedPaths = std::vector<std::pair<QString, QString>>;
	CHECK(runStep(session, Session::Step::Apply, always) == RenamedPaths{ { folder + '/', tree.path(QSL("folder.v2_x/")) } });
	CHECK(session.rows()[0].newName == QSL("folder.v2_x_x"));
	CHECK(session.pathsRenamedBy(Session::Step::Undo) == QStringList{ tree.path(QSL("folder.v2_x/")) });

	CHECK(runStep(session, Session::Step::Undo, always) == RenamedPaths{ { tree.path(QSL("folder.v2_x/")), folder + '/' } });
	CHECK(session.rows()[0].newName == QSL("folder.v2_x"));
}

TEST_CASE("Batch rename session - items under a renamed folder move with it; undo restores them", "[batchrename]")
{
	TempTree tree;
	const QString folder = tree.makeDir(QSL("dir"));
	const QString file = tree.makeFile(QSL("dir/inner.txt"));
	QStringList paths{ folder, file };

	SECTION("the folder before the item under it") {}
	SECTION("the folder after the item under it") { std::ranges::reverse(paths); }

	Session session{ itemsAt(paths) };
	const auto rowAt = [&session](const QString& name) -> const Session::Row& {
		const auto row = std::ranges::find_if(session.rows(), [&name](const Session::Row& r) { return r.source.name == name; });
		REQUIRE(row != session.rows().end());
		return *row;
	};

	using RenamedPaths = std::vector<std::pair<QString, QString>>;
	session.setRules(nameMask(QSL("[N]_x")));
	CHECK(runStep(session, Session::Step::Apply, always) == RenamedPaths{
		{ folder + '/', tree.path(QSL("dir_x/")) },
		{ file, tree.path(QSL("dir_x/inner_x.txt")) },
	});
	CHECK(QFile::exists(tree.path(QSL("dir_x/inner_x.txt"))));
	CHECK(rowAt(QSL("dir_x")).outcome == Session::Outcome::Renamed);
	CHECK(rowAt(QSL("inner_x")).path.value() == tree.path(QSL("dir_x/inner_x.txt")));
	CHECK(rowAt(QSL("inner_x")).source.parentFolderName == QSL("dir_x"));

	CHECK(runStep(session, Session::Step::Undo, always) == RenamedPaths{
		{ tree.path(QSL("dir_x/")), folder + '/' },
		{ tree.path(QSL("dir_x/inner_x.txt")), file },
	});
	CHECK(QFile::exists(file));
	CHECK(rowAt(QSL("inner")).outcome == Session::Outcome::Renamed);
	CHECK(rowAt(QSL("inner")).path.value() == file);
}

TEST_CASE("Batch rename session - an item the rules leave unchanged moves with its renamed folder", "[batchrename]")
{
	TempTree tree;
	const QString folder = tree.makeDir(QSL("dir"));
	const QString file = tree.makeFile(QSL("dir/inner.txt"));
	Session session{ itemsAt({ file, folder }) };

	BatchRenameRules rules;
	rules.find = QSL("dir");
	rules.replaceWith = QSL("folder");
	session.setRules(rules);
	REQUIRE(session.rows()[0].state == Session::PreviewState::Unchanged);

	runStep(session, Session::Step::Apply, always);
	CHECK(session.rows()[0].path.value() == tree.path(QSL("folder/inner.txt")));
	CHECK(session.rows()[0].source.parentFolderName == QSL("folder"));
}

TEST_CASE("Batch rename session - a renamed file keeps its modification time and takes the new extension", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	{
		QFile file{ a };
		REQUIRE(file.open(QFile::Append));
		REQUIRE(file.setFileTime(QDateTime{ QDate{ 2001, 6, 15 }, QTime{ 12, 0 } }, QFileDevice::FileModificationTime));
	}
	Session session{ itemsAt({ a }) };

	BatchRenameRules rules = nameMask(QSL("[N]_[Y]"));
	rules.extensionMask = QSL("[E]2");
	session.setRules(rules);
	runStep(session, Session::Step::Apply, always);
	CHECK(session.rows()[0].path.name() == QSL("a_2001.txt2"));
	CHECK(session.rows()[0].newName == QSL("a_2001_2001.txt22"));
}

#ifdef __APPLE__
TEST_CASE("Batch rename session - a folder renamed to a bundle's name becomes a bundle and its name has an extension", "[batchrename]")
{
	TempTree tree;
	const QString folder = tree.makeDir(QSL("tool"));
	Session session{ itemsAt({ folder }) };

	session.setRules(nameMask(QSL("[N].app")));
	using RenamedPaths = std::vector<std::pair<QString, QString>>;
	CHECK(runStep(session, Session::Step::Apply, always) == RenamedPaths{ { folder + '/', tree.path(QSL("tool.app/")) } });

	session.setRules(nameMask(QSL("[N]_x")));
	CHECK(session.rows()[0].newName == QSL("tool_x.app"));
}
#endif

TEST_CASE("Batch rename session - a stopped batch marks the items it did not reach and leaves nothing to undo", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	Session session{ itemsAt({ a }) };

	session.setRules(nameMask(QSL("[N]_x")));
	runStep(session, Session::Step::Apply, [] { return false; });
	CHECK(QFile::exists(a));
	CHECK(session.rows()[0].outcome == Session::Outcome::Cancelled);
	CHECK_FALSE(session.canRun(Session::Step::Undo));
}

TEST_CASE("Batch rename session - neither step can run while one is started", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	Session session{ itemsAt({ a }) };
	session.setRules(nameMask(QSL("[N]_x")));

	const std::vector<BatchRenameItem> items = session.startStep(Session::Step::Apply);
	CHECK(items.size() == 1);
	CHECK_FALSE(session.canRun(Session::Step::Apply));
	CHECK_FALSE(session.canRun(Session::Step::Undo));

	session.finishStep(batchRename(items, always));
	CHECK(session.rows()[0].outcome == Session::Outcome::Renamed);
	CHECK(session.canRun(Session::Step::Undo));
}

TEST_CASE("Batch rename run - renames a step's items on its thread; the session then shows the outcomes", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	const QString b = tree.makeFile(QSL("b.txt"));
	Session session{ itemsAt({ a, b }) };
	session.setRules(nameMask(QSL("[N]_x")));

	CBatchRenameRun renaming{ session.startStep(Session::Step::Apply) };
	REQUIRE(finishesInTime(renaming));
	CHECK(renaming.percent() == 100);

	CHECK(session.finishStep(renaming.results()).size() == 2);
	CHECK(QFile::exists(tree.path(QSL("a_x.txt"))));
	CHECK(QFile::exists(tree.path(QSL("b_x.txt"))));
	for (const Session::Row& row : session.rows())
		CHECK(row.outcome == Session::Outcome::Renamed);
}

TEST_CASE("Batch rename run - a cancellation the user declines resumes the renaming and it finishes", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	const QString b = tree.makeFile(QSL("b.txt"));
	Session session{ itemsAt({ a, b }) };
	session.setRules(nameMask(QSL("[N]_x")));

	CBatchRenameRun renaming{ session.startStep(Session::Step::Apply) };
	CHECK_FALSE(renaming.confirmCancelWhilePaused([] { return false; }));
	REQUIRE(finishesInTime(renaming));

	session.finishStep(renaming.results());
	for (const Session::Row& row : session.rows())
		CHECK(row.outcome == Session::Outcome::Renamed);
}

TEST_CASE("Batch rename run - a confirmed cancellation leaves it paused; cancelAndWait() then returns and the items it did not reach stay as they were", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	const QString b = tree.makeFile(QSL("b.txt"));
	Session session{ itemsAt({ a, b }) };
	session.setRules(nameMask(QSL("[N]_x")));

	CBatchRenameRun renaming{ session.startStep(Session::Step::Apply) };
	CHECK(renaming.confirmCancelWhilePaused([] { return true; }));
	renaming.cancelAndWait();
	REQUIRE(renaming.finished());

	// The pause may come after some items: each one is renamed or untouched, as its outcome says
	session.finishStep(renaming.results());
	for (const auto& [row, oldName, newName] : { std::tuple{ 0, QSL("a.txt"), QSL("a_x.txt") }, std::tuple{ 1, QSL("b.txt"), QSL("b_x.txt") } })
	{
		const Session::Outcome outcome = session.rows()[row].outcome;
		CHECK((outcome == Session::Outcome::Renamed || outcome == Session::Outcome::Cancelled));
		CHECK(QFile::exists(tree.path(newName)) == (outcome == Session::Outcome::Renamed));
		CHECK(QFile::exists(tree.path(oldName)) == (outcome == Session::Outcome::Cancelled));
	}
}

TEST_CASE("Batch rename run - destroying a paused run returns", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	Session session{ itemsAt({ a }) };
	session.setRules(nameMask(QSL("[N]_x")));

	{
		CBatchRenameRun renaming{ session.startStep(Session::Step::Apply) };
		renaming.pause();
	}

	SUCCEED("The destructor woke the paused renaming and joined it");
}

TEST_CASE("Batch rename session - an item whose new name is taken outside the batch fails and says why", "[batchrename]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.txt"));
	tree.makeFile(QSL("b.txt"));
	Session session{ itemsAt({ a }) };

	session.setRules(nameMask(QSL("b")));
	REQUIRE(session.canRun(Session::Step::Apply));
	runStep(session, Session::Step::Apply, always);
	CHECK(QFile::exists(a));
	CHECK(session.rows()[0].outcome == Session::Outcome::Failed);
	CHECK(session.rows()[0].failure.has_value());
	CHECK(Session::statusOf(session.rows()[0]).tone == Session::Tone::Error);
	CHECK_FALSE(session.canRun(Session::Step::Undo));
}

TEST_CASE("Batch rename session - the saved options come back and the masks start at the defaults", "[batchrename]")
{
	BatchRenameRules rules = nameMask(QSL("[N]_x"));
	rules.findIsRegex = true;
	rules.findIsCaseSensitive = true;
	rules.counterStart = 7;
	rules.counterStep = 3;
	rules.counterDigits = 4;
	Session::saveOptions(rules);

	const BatchRenameRules initial = Session::initialRules();
	CHECK(initial.findIsRegex);
	CHECK(initial.findIsCaseSensitive);
	CHECK(initial.counterStart == 7);
	CHECK(initial.counterStep == 3);
	CHECK(initial.counterDigits == 4);
	CHECK(initial.nameMask == BatchRenameRules{}.nameMask);
}
