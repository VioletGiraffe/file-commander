#pragma once

// Submodule includes
#include "file.hpp"
#include "text/cbytesource.h"


#include <memory>

class QString;

// A file's bytes, read on request. The file stays open: others can delete or rename it, but on Windows not rename its folder.
// Replacing it by renaming another file to its name works there only with thin_io::rename_entry(), on NTFS. Then the bytes stay those of the replaced file.
class CFileByteSource final : public CByteSource
{
public:
	// Null when the file cannot be opened
	[[nodiscard]] static std::shared_ptr<const CFileByteSource> open(const QString& path);

	// As it was when the file was opened
	[[nodiscard]] int64_t size() const override { return _size; }
	[[nodiscard]] std::optional<QByteArray> read(int64_t offset, int64_t count) const override;

private:
	CFileByteSource(thin_io::file&& file, int64_t size) noexcept;

private:
	mutable thin_io::file _file; // Reading at a position is safe from several threads at once
	const int64_t _size;
};
