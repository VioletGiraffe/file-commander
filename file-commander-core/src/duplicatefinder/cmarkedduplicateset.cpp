#include "cmarkedduplicateset.h"

#include <algorithm>
#include <utility>

CMarkedDuplicateSet::CMarkedDuplicateSet(DuplicateSet set) :
	_set{ std::move(set) },
	_marked(_set.files.size(), false)
{
}

bool CMarkedDuplicateSet::setMarked(const size_t fileIndex, const bool marked)
{
	if (_marked[fileIndex] == marked)
		return true;
	if (marked && _markedCount + 1 == _marked.size())
		return false;

	_marked[fileIndex] = marked;
	_markedCount = marked ? _markedCount + 1 : _markedCount - 1;
	return true;
}

void CMarkedDuplicateSet::markAllButNewest()
{
	const auto newest = std::ranges::max_element(_set.files, {}, &CFileSystemObject::modificationTime);
	markAllBut(static_cast<size_t>(newest - _set.files.begin()));
}

void CMarkedDuplicateSet::markAllButOldest()
{
	const auto oldest = std::ranges::min_element(_set.files, {}, &CFileSystemObject::modificationTime);
	markAllBut(static_cast<size_t>(oldest - _set.files.begin()));
}

void CMarkedDuplicateSet::unmarkAll()
{
	std::ranges::fill(_marked, false);
	_markedCount = 0;
}

void CMarkedDuplicateSet::markFilesInFolder(const QString& folderPath)
{
#if defined _WIN32 || defined __APPLE__
	constexpr Qt::CaseSensitivity pathCaseSensitivity = Qt::CaseInsensitive;
#else
	constexpr Qt::CaseSensitivity pathCaseSensitivity = Qt::CaseSensitive;
#endif

	std::vector<size_t> indicesInFolder;
	bool anyOtherUnmarked = false;
	for (size_t i = 0; i < _set.files.size(); ++i)
	{
		if (_set.files[i].fullAbsolutePath().startsWith(folderPath, pathCaseSensitivity))
			indicesInFolder.push_back(i);
		else if (!_marked[i])
			anyOtherUnmarked = true;
	}
	if (!anyOtherUnmarked)
		return;

	for (const size_t index : indicesInFolder)
		_marked[index] = true;
	_markedCount = static_cast<size_t>(std::ranges::count(_marked, true));
}

void CMarkedDuplicateSet::removeFiles(const std::function<bool (const CFileSystemObject& file)>& isRemoved)
{
	std::vector<CFileSystemObject> files;
	std::vector<bool> marked;
	for (size_t i = 0; i < _set.files.size(); ++i)
	{
		if (isRemoved(_set.files[i]))
			continue;

		files.push_back(std::move(_set.files[i]));
		marked.push_back(_marked[i]);
	}

	_set.files = std::move(files);
	_marked = std::move(marked);
	_markedCount = static_cast<size_t>(std::ranges::count(_marked, true));
	if (_markedCount == _marked.size())
		unmarkAll();
}

void CMarkedDuplicateSet::markAllBut(const size_t fileIndex)
{
	std::ranges::fill(_marked, true);
	_marked[fileIndex] = false;
	_markedCount = _marked.size() - 1;
}
