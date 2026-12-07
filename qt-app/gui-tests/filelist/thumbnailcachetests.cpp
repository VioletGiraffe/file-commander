// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "utils/systemthumbnail.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <optional>

// The freedesktop.org thumbnail cache serves Linux and FreeBSD
#if !defined _WIN32 && !defined __APPLE__

namespace {

// A thumbnail cache under XDG_CACHE_HOME in a temporary folder, and files to look thumbnails up for
class ThumbnailCache
{
public:
	ThumbnailCache() :
		_previousCacheHome{ qgetenv("XDG_CACHE_HOME") },
		_hadCacheHome{ qEnvironmentVariableIsSet("XDG_CACHE_HOME") }
	{
		REQUIRE(_root.isValid());
		qputenv("XDG_CACHE_HOME", _root.filePath(QStringLiteral("cache")).toUtf8());
	}

	~ThumbnailCache()
	{
		if (_hadCacheHome)
			qputenv("XDG_CACHE_HOME", _previousCacheHome);
		else
			qunsetenv("XDG_CACHE_HOME");
	}

	[[nodiscard]] QString createFile(const QString& name) const
	{
		const QString path = _root.filePath(name);
		QFile file{ path };
		REQUIRE(file.open(QIODevice::WriteOnly));
		REQUIRE(file.write("content") == 7);
		return path;
	}

	// The folder part is escaped as systemThumbnail does: the tests check the escaping of file names
	[[nodiscard]] QByteArray uriOf(const QByteArray& escapedName) const
	{
		return "file://" + QFile::encodeName(_root.path()).toPercentEncoding("/!$&'()*+,:=@") + '/' + escapedName;
	}

	// A width x width/2 image, so that its width shows which folder it came from. No Thumb::MTime when mtime is empty.
	QString storeThumbnail(const QByteArray& uri, const QString& folder, const int width, const std::optional<qint64> mtime) const
	{
		QImage image{ width, width / 2, QImage::Format_RGB32 };
		image.fill(Qt::darkCyan);
		image.setText(QStringLiteral("Thumb::URI"), QString::fromUtf8(uri));
		if (mtime)
			image.setText(QStringLiteral("Thumb::MTime"), QString::number(*mtime));

		const QString folderPath = _root.filePath(QStringLiteral("cache/thumbnails/") + folder);
		REQUIRE(QDir{}.mkpath(folderPath));
		const QString path = folderPath + '/' + QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex()) + QStringLiteral(".png");
		REQUIRE(image.save(path, "PNG"));
		return path;
	}

private:
	QTemporaryDir _root;
	QByteArray _previousCacheHome;
	bool _hadCacheHome;
};

[[nodiscard]] qint64 modificationTime(const QString& path)
{
	return QFileInfo{ path }.lastModified().toSecsSinceEpoch();
}

}

TEST_CASE("A cached thumbnail is found under the MD5 of the file's URI as GLib escapes it", "[thumbnails]")
{
	const ThumbnailCache cache;
	// The URI is GLib's g_filename_to_uri output for this name, measured on Ubuntu 24.04
	const QString file = cache.createFile(QStringLiteral("a b;c@d+e,f&g=h$i!j~k(l)m*n'o#p?q%r[s]t ü.txt"));
	cache.storeThumbnail(cache.uriOf("a%20b%3Bc@d+e,f&g=h$i!j~k(l)m*n'o%23p%3Fq%25r%5Bs%5Dt%20%C3%BC.txt"), QStringLiteral("large"), 256, modificationTime(file));

	const QImage thumbnail = systemThumbnail(file, 256, ThumbnailSource::CacheOrExtract);
	CHECK(thumbnail.width() == 256);
	CHECK(thumbnail.format() == QImage::Format_ARGB32_Premultiplied);
}

TEST_CASE("The smallest cached size at least the requested one is used", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("photo.jpg"));
	const QByteArray uri = cache.uriOf("photo.jpg");
	cache.storeThumbnail(uri, QStringLiteral("normal"), 128, modificationTime(file));
	cache.storeThumbnail(uri, QStringLiteral("x-large"), 512, modificationTime(file));

	CHECK(systemThumbnail(file, 100, ThumbnailSource::CacheOrExtract).width() == 128);
	CHECK(systemThumbnail(file, 200, ThumbnailSource::CacheOrExtract).width() == 512);
	CHECK(systemThumbnail(file, 600, ThumbnailSource::CacheOrExtract).isNull());
}

TEST_CASE("A thumbnail whose Thumb::MTime is not the file's modification time is stale", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("photo.jpg"));
	cache.storeThumbnail(cache.uriOf("photo.jpg"), QStringLiteral("normal"), 128, modificationTime(file) - 60);
	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract).isNull());

	cache.storeThumbnail(cache.uriOf("photo.jpg"), QStringLiteral("normal"), 128, modificationTime(file));
	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract).width() == 128);
}

TEST_CASE("A thumbnail without Thumb::MTime is current when it is no older than the file", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("photo.jpg"));
	const QString thumbnail = cache.storeThumbnail(cache.uriOf("photo.jpg"), QStringLiteral("normal"), 128, std::nullopt);
	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract).width() == 128);

	QFile thumbnailFile{ thumbnail };
	REQUIRE(thumbnailFile.open(QIODevice::ReadWrite));
	REQUIRE(thumbnailFile.setFileTime(QFileInfo{ file }.lastModified().addSecs(-60), QFileDevice::FileModificationTime));
	thumbnailFile.close();
	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract).isNull());
}

#endif
