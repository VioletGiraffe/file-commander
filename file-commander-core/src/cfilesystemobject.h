#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
#include <QStringBuilder>
#include <QStringView>
RESTORE_COMPILER_WARNINGS

#include <optional>
#include <stdint.h>
#include <time.h>
#include <vector>

namespace thin_io { struct directory_entry; }

// Return the list of consecutive full paths leading from the specified target to its root.
// E. g. C:/Users/user/Documents/ -> {C:/Users/user/Documents/, C:/Users/user/, C:/Users/, C:/}
// Empty for a path that is not absolute.
std::vector<QString> pathHierarchy(const QString& path);

// A view into absolutePath: the folder holding its item, ending with '/'. Empty for a root.
[[nodiscard]] QStringView parentFolderOf(const QString& absolutePath);

// The deepest folder that is or holds each path; a path not ending with '/' counts as its parent folder. Empty when there is none.
// The paths are spelled as CFileSystemObject::fullAbsolutePath().
// The items found under the paths are listed in it: see fileListFolderPrefix().
[[nodiscard]] QString deepestFolderHolding(const std::vector<QString>& paths);

// Whether the folder at path, or the target of a link to one, is a bundle.
// macOS: reads the disk.
// Elsewhere: always false.
[[nodiscard]] bool isBundleFolder(const QString& path, bool isLink);

// CFileSystemObject::hash() of the object with this fullAbsolutePath()
// An empty path hashes to 0, so every empty object does: simpler for the callers
[[nodiscard]] uint64_t pathHash(const QString& fullAbsolutePath);

enum FileSystemObjectType : uint8_t { UnknownType, Directory, File, Bundle };

// Field order: what sorting and lookups read comes first; the one-byte fields share one 8-byte slot
struct CFileSystemObjectProperties {
	QString fullPath;
	FileSystemObjectType type = UnknownType;
	bool exists = false;
	// Symlink or junction; a Windows .lnk shortcut is not a link but a regular file
	bool isLink = false;
	// Windows: the hidden attribute, except on a drive root. POSIX: a leading dot, or UF_HIDDEN where the platform has it.
	bool isHidden = false;
	// POSIX: any execute permission bit. Windows: an .exe, .com, .bat or .cmd file.
	bool isExecutable = false;
	// The [..] entry, named ".."; fullPath is the parent folder's
	bool isCdUp = false;
	uint64_t size = 0;
	uint64_t hash = 0;
	// Seconds since the epoch; 0 when unknown, e.g. a creation time the filesystem does not record
	time_t modificationTime = 0;
	time_t creationTime = 0;
};

// A listed child of a folder, read from its directory_entry without building a CFileSystemObject: names and paths are built on each call.
// Must not outlive the parent path and the entry it references.
class FileSystemEntryView
{
public:
	// parentPath ends with a separator
	FileSystemEntryView(const QString& parentPath, const thin_io::directory_entry& entry) noexcept;

	// The same values as in CFileSystemObject: isDir() is also true for a bundle
	[[nodiscard]] bool isFile() const noexcept { return _type == File; }
	[[nodiscard]] bool isDir() const noexcept { return _type == Directory; }
	[[nodiscard]] bool isLink() const noexcept { return _isLink; }
	[[nodiscard]] bool isHidden() const noexcept;
	[[nodiscard]] uint64_t size() const noexcept { return _size; }
	// macOS: reads the disk
	[[nodiscard]] bool isBundle() const;

	[[nodiscard]] QString fullName() const;
	[[nodiscard]] QString fullAbsolutePath() const;

private:
	friend class CFileSystemObject;

	const QString& _parentPath;
	const thin_io::directory_entry& _entry;
	FileSystemObjectType _type = UnknownType; // Never Bundle: see isBundle()
	bool _isLink = false;
	uint64_t _size = 0;
};

class CFileSystemObject
{
public:
	CFileSystemObject() = default;
	CFileSystemObject(CFileSystemObject&&) noexcept = default;
	CFileSystemObject(const CFileSystemObject&) = default;

	// Either separator on Windows. A path that is not absolute makes an empty object: see resolveUserPath() for typed text.
	// Windows: the size and the times come from the folder's listing, which can lag behind a file being written or changed through another hard link.
	explicit CFileSystemObject(const QString& path);
	// A listed child of parentPath, which ends with a separator
	CFileSystemObject(const QString& parentPath, const thin_io::directory_entry& entry);
	explicit CFileSystemObject(const FileSystemEntryView& entry);

	// Builds the object in memory, deriving the hash and the name split from fullPath
	explicit CFileSystemObject(CFileSystemObjectProperties properties);

	// The [..] entry of dirPath's listing: the parent folder. Empty for a root.
	[[nodiscard]] static std::optional<CFileSystemObject> cdUpEntryOf(const QString& dirPath);
	// A directory at path, from the path's spelling alone, without reading the disk: only the path, type, hash and names are set.
	// Empty for a path that is not absolute.
	[[nodiscard]] static CFileSystemObject unverifiedDirectory(const QString& path);

	template <typename T, typename U>
	explicit CFileSystemObject(QStringBuilder<T, U>&& stringBuilder) : CFileSystemObject((QString)std::forward<QStringBuilder<T, U>>(stringBuilder)) {}

	~CFileSystemObject() noexcept = default;

	CFileSystemObject& operator=(CFileSystemObject&&) = default;
	CFileSystemObject& operator=(const CFileSystemObject&) = default;

	CFileSystemObject& operator=(const QString& path);

	void setPath(const QString& path);

	[[nodiscard]] bool operator==(const CFileSystemObject& other) const;

// Information about this object
	[[nodiscard]] bool isValid() const;

	[[nodiscard]] bool exists() const;
	[[nodiscard]] FileSystemObjectType type() const;
	[[nodiscard]] bool isFile() const;
	[[nodiscard]] bool isDir() const;
	[[nodiscard]] bool isBundle() const;
	[[nodiscard]] bool isCdUp() const; // returns true if it's ".." item
	[[nodiscard]] bool isExecutable() const;
	[[nodiscard]] bool isHidden() const;

	// fullAbsolutePath() returns by reference, the names as views into it, parentDirPath() by value.
	// The && overloads return a copy: a reference or a view taken from a temporary object would dangle.
	[[nodiscard]] const QString& fullAbsolutePath() const &;
	[[nodiscard]] QString fullAbsolutePath() const &&;
	[[nodiscard]] QString parentDirPath() const;
	[[nodiscard]] uint64_t size() const;
	[[nodiscard]] uint64_t hash() const;
	[[nodiscard]] bool isLink() const;

	[[nodiscard]] time_t creationTime() const;
	[[nodiscard]] time_t modificationTime() const;

	// A hack to store the size of a directory after it's calculated
	void setDirSize(uint64_t size);

	// File name without its extension, or folder name
	[[nodiscard]] QStringView name() const &;
	[[nodiscard]] QString name() const &&;
	// Filename + suffix for files, same as name() for folders
	[[nodiscard]] QStringView fullName() const &;
	[[nodiscard]] QString fullName() const &&;
	[[nodiscard]] QStringView extension() const &;
	[[nodiscard]] QString extension() const &&;

private:
	// Only called by the constructors, on a default-constructed object. Appends the separator to a directory's fullPath.
	void loadProperties(QString fullPath, const thin_io::directory_entry& entry);
	// Sets _nameStart and _extensionDot; requires the final fullPath and type
	void locateNameAndExtension();

private:
	// Member order: what the name getters, sorting and lookups read fits in the first 64 bytes
	// The name runs from _nameStart to the end of fullPath, less a directory's trailing separator
	uint32_t                    _nameStart = 0;
	// The dot before the extension; the name's end when there is no extension
	uint32_t                    _extensionDot = 0;
	CFileSystemObjectProperties _properties;
};
