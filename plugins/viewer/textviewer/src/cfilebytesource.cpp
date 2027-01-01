#include "cfilebytesource.h"


// Submodule includes
#include "qt_paths.hpp" // thin_io


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <utility>

std::shared_ptr<const CFileByteSource> CFileByteSource::open(const QString& path)
{
	thin_io::file file;
	if (!file.open(thin_io::native_path(path).data(), thin_io::file::access_mode::Read))
		return {};

	const std::optional<uint64_t> size = file.size();
	if (!size)
		return {};

	return std::shared_ptr<const CFileByteSource>{ new CFileByteSource{ std::move(file), static_cast<int64_t>(*size) } };
}

CFileByteSource::CFileByteSource(thin_io::file&& file, int64_t size) noexcept : _file{ std::move(file) }, _size{ size }
{
}

std::optional<QByteArray> CFileByteSource::read(int64_t offset, int64_t count) const
{
	QByteArray bytes{ static_cast<qsizetype>(count), Qt::Uninitialized };
	for (int64_t done = 0; done < count; )
	{
		const std::optional<uint64_t> bytesRead = _file.pread(bytes.data() + done, static_cast<uint64_t>(count - done), static_cast<uint64_t>(offset + done));
		if (!bytesRead || *bytesRead == 0) // 0: the file has shrunk
			return std::nullopt;

		done += static_cast<int64_t>(*bytesRead);
	}

	return bytes;
}
