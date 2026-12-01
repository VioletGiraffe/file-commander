#include "cfilesystemobject.h"

#include "filesystemhelperfunctions.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "directoryscan/thinioqstring.h"
#include "fs.hpp" // thin_io
#include "paths/pathsyntax.h"
#include "qt_paths.hpp" // thin_io
#include "qtcore_helpers/qstring_hash.hpp"


#include <algorithm>
#include <assert.h>
#include <utility>

CFileSystemObject::CFileSystemObject(const QString& path)
{
	QString absolutePath = normalizedAbsolutePath(path);
	if (absolutePath.isEmpty())
		return;

	if (const auto entry = getDirectoryEntry(absolutePath))
	{
		loadProperties(std::move(absolutePath), *entry);
		// Explorer and Qt ignore the hidden attribute a drive root reports
		if (entry->name.empty())
			_properties.isHidden = false;

		return;
	}

	// Nothing to inspect: the spelling is the only classification
	_properties.fullPath = std::move(absolutePath);
	if (path.endsWith('/') || path.endsWith(nativeSeparator()))
	{
		_properties.type = Directory;
		if (!_properties.fullPath.endsWith('/'))
			_properties.fullPath.append('/');
	}

	_properties.hash = pathHash(_properties.fullPath);
	locateNameAndExtension();
}

CFileSystemObject::CFileSystemObject(const QString& parentPath, const thin_io::directory_entry& entry)
{
	assert_debug_only(parentPath.endsWith('/'));

	loadProperties(parentPath % thin_io::to_qstring(entry.name), entry);
}

CFileSystemObject::CFileSystemObject(const FileSystemEntryView& entry) : CFileSystemObject{ entry._parentPath, entry._entry }
{
}

// The target of a live link, otherwise the entry itself: a broken link keeps its own kind and times
[[nodiscard]] static const thin_io::entry_status& describedStatus(const thin_io::directory_entry& entry) noexcept
{
	return entry.attributes.is_link && entry.link_target ? *entry.link_target : entry;
}

struct ListedTypeAndSize
{
	FileSystemObjectType type = UnknownType; // Never Bundle: only the path tells a bundle
	uint64_t size = 0;
};

[[nodiscard]] static ListedTypeAndSize listedTypeAndSize(const thin_io::directory_entry& entry) noexcept
{
	const thin_io::entry_status& described = describedStatus(entry);
	switch (described.attributes.kind)
	{
	case thin_io::entry_kind::directory:
		return { .type = Directory };
	case thin_io::entry_kind::regular_file:
		return { .type = File, .size = described.logical_size.value_or(0) };
	default:
		// A link to anything else, or a broken POSIX link, is shown as a file so delete can unlink it
		if (entry.attributes.is_link)
			return { .type = File, .size = described.logical_size.value_or(0) };
		return {};
	}
}

[[nodiscard]] static bool isHiddenEntry(const thin_io::directory_entry& entry) noexcept
{
#ifdef _WIN32
	return entry.attributes.hidden;
#else
	return entry.attributes.hidden || entry.name.starts_with('.');
#endif
}

#ifdef __APPLE__
// path: a folder, or a link to one.
// Reads the disk.
[[nodiscard]] static bool isBundleFolder(const QString& path, const bool isLink)
{
	return thin_io::is_package(thin_io::native_path(path).data(), isLink ? thin_io::link_behavior::follow : thin_io::link_behavior::do_not_follow).value_or(false);
}
#endif

FileSystemEntryView::FileSystemEntryView(const QString& parentPath, const thin_io::directory_entry& entry) noexcept :
	_parentPath{ parentPath }, _entry{ entry }, _isLink{ entry.attributes.is_link }
{
	assert_debug_only(parentPath.endsWith('/'));

	const auto [type, size] = listedTypeAndSize(entry);
	_type = type;
	_size = size;
}

bool FileSystemEntryView::isHidden() const noexcept
{
	return isHiddenEntry(_entry);
}

bool FileSystemEntryView::isBundle() const
{
#ifdef __APPLE__
	return _type == Directory && isBundleFolder(_parentPath % thin_io::to_qstring(_entry.name), _isLink);
#else
	return false;
#endif
}

QString FileSystemEntryView::fullName() const
{
	return thin_io::to_qstring(_entry.name);
}

QString FileSystemEntryView::fullAbsolutePath() const
{
	// A directory's path ends with a separator, as in CFileSystemObject
	if (_type == Directory)
		return _parentPath % thin_io::to_qstring(_entry.name) % u'/';
	return _parentPath % thin_io::to_qstring(_entry.name);
}

uint64_t pathHash(const QString& fullAbsolutePath)
{
	return fullAbsolutePath.isEmpty() ? 0 : QStringHash{}(fullAbsolutePath);
}

CFileSystemObject::CFileSystemObject(CFileSystemObjectProperties properties) : _properties(std::move(properties))
{
	assert_r(_properties.type != Directory || _properties.fullPath.endsWith('/'));
	_properties.hash = pathHash(_properties.fullPath);
	locateNameAndExtension();
}

QStringView parentFolderOf(const QString& absolutePath)
{
	// A folder's own trailing separator is not the one before its name
	return QStringView{ absolutePath }.first(absolutePath.lastIndexOf('/', absolutePath.endsWith('/') ? -2 : -1) + 1);
}

QString deepestFolderHolding(const QStringList& paths)
{
	QStringList absolutePaths;
	for (const QString& path : paths)
		absolutePaths.push_back(CFileSystemObject{ path }.fullAbsolutePath());

	std::vector<QStringView> folders;
	for (const QString& path : absolutePaths)
		folders.push_back(path.endsWith(u'/') ? QStringView{ path } : parentFolderOf(path));

	return deepestCommonFolder(folders);
}

CFileSystemObject& CFileSystemObject::operator=(const QString& path)
{
	setPath(path);
	return *this;
}

std::optional<CFileSystemObject> CFileSystemObject::cdUpEntryOf(const QString& dirPath)
{
	if (isRootPath(dirPath))
		return {};

	CFileSystemObjectProperties properties;
	properties.fullPath = parentFolderOf(dirPath).toString();
	properties.type = Directory;
	properties.exists = true;
	properties.isCdUp = true;
	return CFileSystemObject{ std::move(properties) };
}

CFileSystemObject CFileSystemObject::unverifiedDirectory(const QString& path)
{
	CFileSystemObjectProperties properties;
	properties.fullPath = normalizedAbsolutePath(path);
	if (properties.fullPath.isEmpty())
		return {};

	if (!properties.fullPath.endsWith('/'))
		properties.fullPath.append('/');
	properties.type = Directory;
	return CFileSystemObject{ std::move(properties) };
}

// The first position where a dot can start an extension.
// POSIX: a leading dot belongs to the name, so .bashrc has no extension.
// Windows: .jpg is a JPG file with an empty name, as Windows software treats it.
static constexpr qsizetype FirstExtensionDotIndex =
#ifdef _WIN32
	0;
#else
	1;
#endif

// A directory's trailing separator is not part of its name
[[nodiscard]] static qsizetype nameEndIn(const QString& fullPath) noexcept
{
	return fullPath.endsWith('/') ? fullPath.size() - 1 : fullPath.size();
}

void CFileSystemObject::locateNameAndExtension()
{
	const QStringView fullPath{ _properties.fullPath };
	const qsizetype nameEnd = nameEndIn(_properties.fullPath);
	const qsizetype lastSlash = fullPath.first(nameEnd).lastIndexOf('/');
	// No separator before the name's end: a root, which has no name
	const qsizetype nameStart = lastSlash < 0 ? nameEnd : lastSlash + 1;
	_nameStart = static_cast<uint32_t>(nameStart);
	_extensionDot = static_cast<uint32_t>(nameEnd);
	if (_properties.type == Directory)
		return;

	const QStringView fullName = fullPath.sliced(nameStart, nameEnd - nameStart);
	const qsizetype lastDot = fullName.lastIndexOf('.');
	// A trailing dot starts no extension
	if (lastDot >= FirstExtensionDotIndex && lastDot != fullName.size() - 1)
		_extensionDot = static_cast<uint32_t>(nameStart + lastDot);
}

#ifdef _WIN32
[[nodiscard]] static bool hasExecutableExtension(const QStringView extension)
{
	static constexpr QLatin1StringView ExecutableExtensions[]{ QLatin1StringView{ "exe" }, QLatin1StringView{ "com" }, QLatin1StringView{ "bat" }, QLatin1StringView{ "cmd" } };
	return std::any_of(std::begin(ExecutableExtensions), std::end(ExecutableExtensions), [&extension](const QLatin1StringView executableExtension) {
		return extension.compare(executableExtension, Qt::CaseInsensitive) == 0;
	});
}
#endif

void CFileSystemObject::loadProperties(QString fullPath, const thin_io::directory_entry& entry)
{
	_properties.isLink = entry.attributes.is_link;
	_properties.exists = true;

	const auto [type, size] = listedTypeAndSize(entry);
	_properties.type = type;
	_properties.size = size;
	if (type == Directory)
	{
#ifdef __APPLE__
		if (isBundleFolder(fullPath, _properties.isLink))
			_properties.type = Bundle;
#endif
		// "dir" and "dir/" must hash the same
		if (!fullPath.endsWith('/'))
			fullPath.append('/');
	}

	_properties.fullPath = std::move(fullPath);
	_properties.hash = pathHash(_properties.fullPath);
	locateNameAndExtension();

	const thin_io::entry_status& described = describedStatus(entry);
	_properties.creationTime = static_cast<time_t>(described.times.creation.seconds);
	_properties.modificationTime = static_cast<time_t>(described.times.last_write.seconds);

	_properties.isHidden = isHiddenEntry(entry);

#ifdef _WIN32
	_properties.isExecutable = _properties.type == File && hasExecutableExtension(extension());
#else
	// A broken link's own mode grants nothing
	const bool isBrokenLink = _properties.isLink && !entry.link_target;
	_properties.isExecutable = !isBrokenLink && described.permissions && (described.permissions->mode & 0111) != 0;
#endif
}

void CFileSystemObject::setPath(const QString& path)
{
	*this = path.isEmpty() ? CFileSystemObject{} : CFileSystemObject{ path };
}

bool CFileSystemObject::operator==(const CFileSystemObject& other) const
{
	return hash() == other.hash();
}


// Information about this object
bool CFileSystemObject::isValid() const
{
	return hash() != 0;
}

bool CFileSystemObject::exists() const
{
	return _properties.exists;
}

FileSystemObjectType CFileSystemObject::type() const
{
	return _properties.type;
}

bool CFileSystemObject::isFile() const
{
	return _properties.type == File;
}

bool CFileSystemObject::isDir() const
{
	return _properties.type == Directory || _properties.type == Bundle;
}

bool CFileSystemObject::isBundle() const
{
	return _properties.type == Bundle;
}

bool CFileSystemObject::isCdUp() const
{
	return _properties.isCdUp;
}

bool CFileSystemObject::isExecutable() const
{
	return _properties.isExecutable;
}

bool CFileSystemObject::isHidden() const
{
	return _properties.isHidden;
}

const QString& CFileSystemObject::fullAbsolutePath() const &
{
	return _properties.fullPath;
}

QString CFileSystemObject::fullAbsolutePath() const &&
{
	return _properties.fullPath;
}

QString CFileSystemObject::parentDirPath() const
{
	QString parentFolder = parentFolderOf(_properties.fullPath).toString();

	assert_debug_only(parentFolder.endsWith('/') || parentFolder.isEmpty());
	return parentFolder;
}

uint64_t CFileSystemObject::size() const
{
	return _properties.size;
}

uint64_t CFileSystemObject::hash() const
{
	return _properties.hash;
}

bool CFileSystemObject::isLink() const
{
	return _properties.isLink;
}

time_t CFileSystemObject::creationTime() const
{
	return _properties.creationTime;
}

time_t CFileSystemObject::modificationTime() const
{
	return _properties.modificationTime;
}

// A hack to store the size of a directory after it's calculated
void CFileSystemObject::setDirSize(uint64_t size)
{
	_properties.size = size;
}

QStringView CFileSystemObject::name() const &
{
	if (_properties.isCdUp)
		return u"..";

	return QStringView{ _properties.fullPath }.sliced(_nameStart, _extensionDot - _nameStart);
}

QString CFileSystemObject::name() const &&
{
	return name().toString();
}

// Filename + suffix for files, same as name() for folders
QStringView CFileSystemObject::fullName() const &
{
	if (_properties.isCdUp)
		return u"..";

	return QStringView{ _properties.fullPath }.sliced(_nameStart, nameEndIn(_properties.fullPath) - _nameStart);
}

QString CFileSystemObject::fullName() const &&
{
	return fullName().toString();
}

QStringView CFileSystemObject::extension() const &
{
	const qsizetype nameEnd = nameEndIn(_properties.fullPath);
	if (_extensionDot >= nameEnd)
		return {};

	return QStringView{ _properties.fullPath }.sliced(_extensionDot + 1, nameEnd - _extensionDot - 1);
}

QString CFileSystemObject::extension() const &&
{
	return extension().toString();
}

// Return the list of consecutive full paths leading from the specified target to its root.
// E. g. C:/Users/user/Documents/ -> {C:/Users/user/Documents/, C:/Users/user/, C:/Users/, C:/}
std::vector<QString> pathHierarchy(const QString& path)
{
#ifdef _WIN32
	assert_r(!path.contains('\\')); // A native-separator path leaking in; elsewhere a backslash is a name character
#endif
	assert_r(!path.contains(QStringLiteral("//")) || !QStringView{ path }.right(path.length() - 2).contains(QLatin1String("//")));

	const qsizetype rootLength = absoluteRootLength(path);
	if (rootLength == 0)
		return {};

	std::vector<QString> result{ path };
	// The separator before the first component is the root's own, so the last parent is the root with its separator
	for (qsizetype end = path.endsWith('/') ? path.size() - 1 : path.size(); end > rootLength;)
	{
		end = path.lastIndexOf('/', end - 1);
		result.push_back(path.left(end + 1));
	}

	return result;
}
