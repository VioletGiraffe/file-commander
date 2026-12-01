#include "controllertesthelpers.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QFileInfo>
RESTORE_COMPILER_WARNINGS

#include <atomic>

TEST_CASE("CController - renaming an item that is not listed does nothing", "[controller][rename]")
{
	clearSavedState();
	TempTree tree;
	const QString listedFolder = tree.makeDir(QStringLiteral("listed"));
	const QString file = tree.makeFile(QStringLiteral("a.txt"));
	ControllerSession session;
	REQUIRE(session->setPath(Panel::LeftPanel, listedFolder, refreshCauseOther) == FileOperationResultCode::Ok);

	// A failed assertion does not fail the test by itself
	std::atomic<bool> assertionFailed{ false };
	AdvancedAssert::setLoggingFunc([&assertionFailed](const char*) { assertionFailed = true; });
	for (const InlineRenameReplacement replacement : { InlineRenameReplacement::Ask, InlineRenameReplacement::Replace })
		CHECK(session->renameItem(Panel::LeftPanel, hashOf(file), QStringLiteral("b.txt"), replacement).status == InlineRenameStatus::NothingToDo);
	AdvancedAssert::setLoggingFunc({});

	CHECK_FALSE(assertionFailed);
	CHECK(QFileInfo::exists(file));
}
