#include "cbatchrenamesession.h"

#include "settings.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "fileoperations/fileoperationtexts.h"
#include "paths/pathsyntax.h"
#include "qtcore_helpers/qstring_hash.hpp"


DISABLE_COMPILER_WARNINGS
#include <3rdparty/ankerl/unordered_dense.h>

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSettings>
#include <QStringBuilder>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <functional>
#include <numeric>
#include <utility>

[[nodiscard]] static BatchRenameSource sourceOf(const CFileSystemObject& item, const CEntryPath& path)
{
	const CEntryPath parent = path.parent();
	return {
		.name = item.name().toString(),
		.extension = item.extension().toString(),
		.parentFolderName = parent.isRoot() ? QString{} : parent.name(),
		.modificationTime = QDateTime::fromSecsSinceEpoch(item.modificationTime()),
	};
}

[[nodiscard]] static bool isFolder(const CBatchRenameSession::Row& row) noexcept
{
	return row.type == Directory || row.type == Bundle;
}

// CFileSystemObject::fullAbsolutePath() of the row's item
[[nodiscard]] static QString fullAbsolutePathOf(const CBatchRenameSession::Row& row)
{
	return isFolder(row) ? withTrailingSeparator(row.path.value()) : row.path.value();
}

// Reads the disk only to tell a bundle on macOS: a rename changes neither the rest of the type nor the modification time
static void setNameAfterRename(CBatchRenameSession::Row& row, const QString& name)
{
	row.path = row.path.parent().child(name);
	if (isFolder(row))
		row.type = isBundleFolder(row.path.value(), row.isLink) ? Bundle : Directory;

	const CFileSystemObject renamedItem{ CFileSystemObjectProperties{ .fullPath = fullAbsolutePathOf(row), .type = row.type } };
	row.source.name = renamedItem.name().toString();
	row.source.extension = renamedItem.extension().toString();
}

// Moves the row to where its nearest moved ancestor is now. movedRows: path before the step -> path now.
static void followMovedAncestor(CBatchRenameSession::Row& row, const QHash<QString, CEntryPath>& movedRows)
{
	for (CEntryPath ancestor = row.path.parent(); ; ancestor = ancestor.parent())
	{
		if (const auto moved = movedRows.constFind(ancestor.value()); moved != movedRows.cend())
		{
			row.path = row.path.withAncestorReplaced(ancestor, *moved);
			row.source.parentFolderName = row.path.parent().name();
			return;
		}

		if (ancestor.isRoot())
			return;
	}
}

CBatchRenameSession::CBatchRenameSession(const std::vector<CFileSystemObject>& items)
{
	for (const CFileSystemObject& item : items)
	{
		// A real panel item always has a valid absolute path
		if (const auto path = parseOperationPath(item.fullAbsolutePath()); path && !path->isRoot())
			_rows.push_back({ .path = *path, .type = item.type(), .isLink = item.isLink(), .source = sourceOf(item, *path) });
	}

	updatePreview();
}

BatchRenameRules CBatchRenameSession::initialRules()
{
	BatchRenameRules rules;
	const QSettings s;
	rules.findIsRegex = s.value(KEY_BATCH_RENAME_FIND_IS_REGEX, rules.findIsRegex).toBool();
	rules.findIsCaseSensitive = s.value(KEY_BATCH_RENAME_FIND_IS_CASE_SENSITIVE, rules.findIsCaseSensitive).toBool();
	rules.counterStart = s.value(KEY_BATCH_RENAME_COUNTER_START, rules.counterStart).toInt();
	rules.counterStep = s.value(KEY_BATCH_RENAME_COUNTER_STEP, rules.counterStep).toInt();
	rules.counterDigits = s.value(KEY_BATCH_RENAME_COUNTER_DIGITS, rules.counterDigits).toInt();
	return rules;
}

void CBatchRenameSession::saveOptions(const BatchRenameRules& rules)
{
	QSettings s;
	s.setValue(KEY_BATCH_RENAME_FIND_IS_REGEX, rules.findIsRegex);
	s.setValue(KEY_BATCH_RENAME_FIND_IS_CASE_SENSITIVE, rules.findIsCaseSensitive);
	s.setValue(KEY_BATCH_RENAME_COUNTER_START, rules.counterStart);
	s.setValue(KEY_BATCH_RENAME_COUNTER_STEP, rules.counterStep);
	s.setValue(KEY_BATCH_RENAME_COUNTER_DIGITS, rules.counterDigits);
}

void CBatchRenameSession::setRules(BatchRenameRules rules)
{
	_rules = std::move(rules);
	for (Row& row : _rows)
	{
		row.outcome = Outcome::None;
		row.failure.reset();
	}
	_showingOutcomes = false;

	updatePreview();
}

CBatchRenameSession::Status CBatchRenameSession::statusOf(const Row& row)
{
	switch (row.outcome)
	{
	case Outcome::None:
		break;
	case Outcome::Renamed:
		return { QObject::tr("Renamed") };
	case Outcome::Unchanged:
		return { QObject::tr("Unchanged") };
	case Outcome::Failed:
		assert_debug_only(row.failure);
		return { QObject::tr("Failed: %1").arg(inlineRenameFailureText(*row.failure)), Tone::Error };
	case Outcome::Cancelled:
		return { QObject::tr("Cancelled") };
	}

	switch (row.state)
	{
	case PreviewState::Unchanged:
		return { QObject::tr("Unchanged"), Tone::Dimmed };
	case PreviewState::Renamable:
		return {};
	case PreviewState::InvalidName:
		return { newNameRejectionText(row.nameRejection), Tone::Error };
	case PreviewState::NameTaken:
		return { QObject::tr("Another item gets the same name"), Tone::Error };
	}

	assert_and_return_unconditional_r("Unknown batch rename preview state", {});
}

bool CBatchRenameSession::canRun(const Step step) const noexcept
{
	if (_startedStep)
		return false;

	if (step == Step::Undo)
		return !_undo.empty();

	return _anyRenamable && !_anyError && !_showingOutcomes;
}

QStringList CBatchRenameSession::pathsRenamedBy(const Step step) const
{
	QStringList paths;
	for (const auto& [row, name] : renamesFor(step))
		paths.push_back(fullAbsolutePathOf(_rows[row]));

	return paths;
}

std::vector<BatchRenameItem> CBatchRenameSession::startStep(const Step step)
{
	assert_and_return_r(canRun(step), {});

	RowRenames renames = step == Step::Apply ? renamesFor(step) : std::exchange(_undo, {});
	std::vector<BatchRenameItem> items;
	items.reserve(renames.size());
	for (const auto& [row, name] : renames)
		items.push_back({ .source = _rows[row].path, .newName = name });

	_startedStep = StartedStep{ .step = step, .renames = std::move(renames) };
	return items;
}

std::vector<std::pair<QString, QString>> CBatchRenameSession::finishStep(const std::vector<std::optional<InlineRenameResult>>& results)
{
	assert_and_return_r(_startedStep, {});
	const auto [step, renames] = *std::exchange(_startedStep, std::nullopt);
	assert_and_return_r(results.size() == renames.size(), {});

	std::vector<const QString*> newNames(_rows.size(), nullptr); // Set for the rows renamed
	for (size_t i = 0; i < results.size(); ++i)
	{
		const auto& [rowIndex, name] = renames[i];
		Row& row = _rows[rowIndex];
		const std::optional<InlineRenameResult>& result = results[i];
		row.failure.reset();
		if (!result)
			row.outcome = Outcome::Cancelled;
		else if (result->status == InlineRenameStatus::Renamed)
		{
			row.outcome = Outcome::Renamed;
			newNames[rowIndex] = &name;
		}
		else if (result->status == InlineRenameStatus::NothingToDo)
			row.outcome = Outcome::Unchanged;
		else
		{
			row.outcome = Outcome::Failed;
			row.failure = *result;
		}
	}

	std::vector<size_t> rowOrder(_rows.size());
	std::iota(rowOrder.begin(), rowOrder.end(), size_t{ 0 });
	// Shallowest first, separators counted: a row moves with its renamed ancestors before setNameAfterRename() reads the disk at its path
	std::ranges::stable_sort(rowOrder, {}, [this](const size_t row) { return _rows[row].path.value().count(u'/'); });

	RowRenames renamed;
	std::vector<std::pair<QString, QString>> renamedPaths;
	QHash<QString, CEntryPath> movedRows; // Path before this step -> path now
	for (const size_t rowIndex : rowOrder)
	{
		Row& row = _rows[rowIndex];
		const CEntryPath oldPath = row.path;
		QString oldFullPath = fullAbsolutePathOf(row);
		if (!movedRows.empty())
			followMovedAncestor(row, movedRows);

		if (const QString* newName = newNames[rowIndex])
		{
			renamed.emplace_back(rowIndex, oldPath.name());
			setNameAfterRename(row, *newName);
			renamedPaths.emplace_back(std::move(oldFullPath), fullAbsolutePathOf(row));
		}

		if (row.path != oldPath)
			movedRows.insert(oldPath.value(), row.path);
	}

	if (step == Step::Apply)
		_undo = std::move(renamed);
	// Until the rules change: a click queued during the renaming must not start another one
	_showingOutcomes = true;

	updatePreview();
	return renamedPaths;
}

CBatchRenameRun::CBatchRenameRun(std::vector<BatchRenameItem> items) :
	_itemCount{ items.size() }
{
	_task.start([this, items{ std::move(items) }](const std::atomic<bool>& cancelled) -> std::optional<Results> {
		return batchRename(items, [this, &cancelled] {
			{
				std::unique_lock locker{ _pauseMutex };
				_resumed.wait(locker, [this, &cancelled] { return !_paused || cancelled; });
			}

			if (cancelled)
				return false;

			++_attempts;
			return true;
		});
	});
}

CBatchRenameRun::~CBatchRenameRun()
{
	cancelAndWait();
}

void CBatchRenameRun::pause()
{
	std::lock_guard locker{ _pauseMutex };
	_paused = true;
}

void CBatchRenameRun::resume()
{
	{
		std::lock_guard locker{ _pauseMutex };
		_paused = false;
	}
	_resumed.notify_all();
}

bool CBatchRenameRun::confirmCancelWhilePaused(const std::function<bool()>& confirm)
{
	pause();
	const bool cancel = confirm();
	if (!cancel)
		resume();
	return cancel;
}

void CBatchRenameRun::cancelAndWait()
{
	// Cancelled before the wake-up: the woken thread must not rename another item
	_task.cancel();
	resume();
	_task.cancelAndWait();
}

int CBatchRenameRun::percent() const noexcept
{
	if (_itemCount == 0)
		return 100;
	return static_cast<int>(std::min<size_t>(_attempts * 100 / _itemCount, 100));
}

CBatchRenameRun::Results CBatchRenameRun::results() const
{
	// Empty if batchRename() threw: its results are lost, so every item reads as never attempted
	if (const std::optional<Results>& results = _task.result())
		return *results;
	return Results(_itemCount);
}

void CBatchRenameSession::updatePreview()
{
	const CBatchRenamePattern pattern{ _rules };
	_findPatternError = pattern.findPatternError();

	// Case-folded where filesystems usually ignore case
	const auto targetKey = [](const Row& row) {
		QString key = row.path.parent().value() % QLatin1Char('/') % row.newName;
#if defined(_WIN32) || defined(__APPLE__)
		key = key.toCaseFolded();
#endif
		return key;
	};

	std::vector<bool> targetIsShared(_rows.size(), false); // With another row
	ankerl::unordered_dense::map<QString, size_t, QStringHash, std::equal_to<>> firstRowByTarget;
	firstRowByTarget.reserve(_rows.size());
	for (size_t i = 0; i < _rows.size(); ++i)
	{
		Row& row = _rows[i];
		row.newName = pattern.newName(row.source, static_cast<int>(i));
		if (const auto [target, inserted] = firstRowByTarget.try_emplace(targetKey(row), i); !inserted)
			targetIsShared[target->second] = targetIsShared[i] = true;
	}

	_anyRenamable = false;
	_anyError = !_findPatternError.isEmpty();
	for (size_t i = 0; i < _rows.size(); ++i)
	{
		Row& row = _rows[i];
		row.nameRejection = NameRejection::None;
		if (row.newName == row.path.name())
			row.state = PreviewState::Unchanged;
		else if (const NameRejection rejection = checkNewEntryName(row.newName); rejection != NameRejection::None)
		{
			row.state = PreviewState::InvalidName;
			row.nameRejection = rejection;
		}
		else if (targetIsShared[i])
			row.state = PreviewState::NameTaken;
		else
			row.state = PreviewState::Renamable;

		_anyRenamable |= row.state == PreviewState::Renamable;
		_anyError |= row.state == PreviewState::InvalidName || row.state == PreviewState::NameTaken;
	}
}

CBatchRenameSession::RowRenames CBatchRenameSession::renamesFor(const Step step) const
{
	if (step == Step::Undo)
		return _undo;

	RowRenames renames;
	for (size_t i = 0; i < _rows.size(); ++i)
	{
		if (_rows[i].state != PreviewState::Unchanged)
			renames.emplace_back(i, _rows[i].newName);
	}

	return renames;
}
