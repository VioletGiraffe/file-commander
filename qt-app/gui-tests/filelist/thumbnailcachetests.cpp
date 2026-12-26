// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "utils/systemthumbnail.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <chrono>
#include <optional>
#include <thread>

// The freedesktop.org thumbnail cache and thumbnailers serve Linux and FreeBSD
#if !defined _WIN32 && !defined __APPLE__

namespace {

class ScopedEnvironmentVariable
{
public:
	ScopedEnvironmentVariable(const char* name, const QByteArray& value) :
		_name{ name },
		_previousValue{ qgetenv(name) },
		_wasSet{ qEnvironmentVariableIsSet(name) }
	{
		qputenv(name, value);
	}

	~ScopedEnvironmentVariable()
	{
		if (_wasSet)
			qputenv(_name, _previousValue);
		else
			qunsetenv(_name);
	}

	ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
	ScopedEnvironmentVariable& operator=(const ScopedEnvironmentVariable&) = delete;

private:
	const char* _name;
	QByteArray _previousValue;
	bool _wasSet;
};

// A thumbnail cache under XDG_CACHE_HOME and thumbnailers under XDG_DATA_HOME in a temporary folder, and files to look thumbnails up for
class ThumbnailCache
{
public:
	ThumbnailCache()
	{
		REQUIRE(_root.isValid());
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

	// Where the cache files a thumbnail of this size for this URI
	[[nodiscard]] QString cachePath(const QByteArray& uri, const QString& folder) const
	{
		return _root.filePath(QStringLiteral("cache/thumbnails/") + folder + '/' + QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex()) + QStringLiteral(".png"));
	}

	[[nodiscard]] QString failureRecordPath(const QByteArray& uri) const
	{
		return cachePath(uri, QStringLiteral("fail/qtutils-thumbnail-factory-1"));
	}

	// A thumbnailer for mimeType that runs `script` in sh with the arguments size, input path, URI, output path
	// thumbnail-<size>.png in the temporary folder, made by makeThumbnailerOutput, is there for the script to copy
	void installThumbnailer(const QString& mimeType, const QString& script, const QString& name = QStringLiteral("test")) const
	{
		const QString scriptPath = _root.filePath(name + QStringLiteral(".sh"));
		QFile scriptFile{ scriptPath };
		REQUIRE(scriptFile.open(QIODevice::WriteOnly));
		REQUIRE(scriptFile.write(script.toUtf8()) > 0);
		scriptFile.close();

		const QString thumbnailersFolder = _root.filePath(QStringLiteral("data/thumbnailers"));
		REQUIRE(QDir{}.mkpath(thumbnailersFolder));
		QFile entry{ thumbnailersFolder + '/' + name + QStringLiteral(".thumbnailer") };
		REQUIRE(entry.open(QIODevice::WriteOnly));
		const QString text = QStringLiteral("[Thumbnailer Entry]\nExec=/bin/sh \"%1\" %s %i %u %o\nMimeType=%2;\n").arg(scriptPath, mimeType);
		REQUIRE(entry.write(text.toUtf8()) > 0);
	}

	void makeThumbnailerOutput(const int width) const
	{
		QImage image{ width, width / 2, QImage::Format_RGB32 };
		image.fill(Qt::darkMagenta);
		REQUIRE(image.save(_root.filePath(QStringLiteral("thumbnail-%1.png").arg(width)), "PNG"));
	}

	[[nodiscard]] QString path() const
	{
		return _root.path();
	}

private:
	// Not under /tmp: a sandboxed thumbnailer has a /tmp of its own, and would not find its script there
	QTemporaryDir _root{ QDir::currentPath() + QStringLiteral("/thumbnails-test-XXXXXX") };
	ScopedEnvironmentVariable _cacheHome{ "XDG_CACHE_HOME", _root.filePath(QStringLiteral("cache")).toUtf8() };
	ScopedEnvironmentVariable _dataHome{ "XDG_DATA_HOME", _root.filePath(QStringLiteral("data")).toUtf8() };
};

[[nodiscard]] qint64 modificationTime(const QString& path)
{
	return QFileInfo{ path }.lastModified().toSecsSinceEpoch();
}

// Copies thumbnail-<size>.png to the output if the arguments are the expected ones, fails otherwise
[[nodiscard]] QString copyingScript(const ThumbnailCache& cache, const QByteArray& expectedUri)
{
	return QStringLiteral("[ -f \"$2\" ] && [ \"$3\" = '%1' ] || exit 1\nexec cp \"%2/thumbnail-$1.png\" \"$4\"\n").arg(QString::fromUtf8(expectedUri), cache.path());
}

}

TEST_CASE("A cached thumbnail is found under the MD5 of the file's URI as GLib escapes it", "[thumbnails]")
{
	const ThumbnailCache cache;
	// The URI is GLib's g_filename_to_uri output for this name, measured on Ubuntu 24.04
	const QString file = cache.createFile(QStringLiteral("a b;c@d+e,f&g=h$i!j~k(l)m*n'o#p?q%r[s]t ü.txt"));
	cache.storeThumbnail(cache.uriOf("a%20b%3Bc@d+e,f&g=h$i!j~k(l)m*n'o%23p%3Fq%25r%5Bs%5Dt%20%C3%BC.txt"), QStringLiteral("large"), 256, modificationTime(file));

	const QImage thumbnail = systemThumbnail(file, 256, ThumbnailSource::CacheOnly).value();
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

	CHECK(systemThumbnail(file, 100, ThumbnailSource::CacheOnly).value().width() == 128);
	CHECK(systemThumbnail(file, 200, ThumbnailSource::CacheOnly).value().width() == 512);
	CHECK(!systemThumbnail(file, 600, ThumbnailSource::CacheOnly).has_value());
}

TEST_CASE("A thumbnail whose Thumb::MTime is not the file's modification time is stale", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("photo.jpg"));
	cache.storeThumbnail(cache.uriOf("photo.jpg"), QStringLiteral("normal"), 128, modificationTime(file) - 60);
	CHECK(!systemThumbnail(file, 128, ThumbnailSource::CacheOnly).has_value());

	cache.storeThumbnail(cache.uriOf("photo.jpg"), QStringLiteral("normal"), 128, modificationTime(file));
	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOnly).value().width() == 128);
}

TEST_CASE("A thumbnail without Thumb::MTime is current when it is no older than the file", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("photo.jpg"));
	const QString thumbnail = cache.storeThumbnail(cache.uriOf("photo.jpg"), QStringLiteral("normal"), 128, std::nullopt);
	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOnly).value().width() == 128);

	QFile thumbnailFile{ thumbnail };
	REQUIRE(thumbnailFile.open(QIODevice::ReadWrite));
	REQUIRE(thumbnailFile.setFileTime(QFileInfo{ file }.lastModified().addSecs(-60), QFileDevice::FileModificationTime));
	thumbnailFile.close();
	CHECK(!systemThumbnail(file, 128, ThumbnailSource::CacheOnly).has_value());
}

TEST_CASE("A missing thumbnail is made by the thumbnailer for the file's type and stored in the cache", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("notes.txt"));
	const QByteArray uri = cache.uriOf("notes.txt");
	cache.installThumbnailer(QStringLiteral("text/plain"), copyingScript(cache, uri));
	cache.makeThumbnailerOutput(256);

	// 200 px: the large folder's size, 256, is the size the thumbnailer is asked for
	CHECK(systemThumbnail(file, 200, ThumbnailSource::CacheOrExtract).value().width() == 256);

	const QString stored = cache.cachePath(uri, QStringLiteral("large"));
	const QImage storedImage{ stored };
	REQUIRE(!storedImage.isNull());
	CHECK(storedImage.text(QStringLiteral("Thumb::URI")) == QString::fromUtf8(uri));
	CHECK(storedImage.text(QStringLiteral("Thumb::MTime")).toLongLong() == modificationTime(file));
	CHECK(QFileInfo{ stored }.permissions() == (QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser));
	CHECK(systemThumbnail(file, 200, ThumbnailSource::CacheOnly).value().width() == 256);
}

TEST_CASE("A thumbnailer is found through the file type's parent types", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("code.c")); // text/x-csrc, a kind of text/plain
	cache.installThumbnailer(QStringLiteral("text/plain"), copyingScript(cache, cache.uriOf("code.c")));
	cache.makeThumbnailerOutput(128);

	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOrExtractWithoutStoring).value().width() == 128);
}

TEST_CASE("Of two thumbnailers for one type the first by file name is used", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("notes.txt"));
	cache.installThumbnailer(QStringLiteral("text/plain"), QStringLiteral("exit 1\n"), QStringLiteral("b"));
	cache.installThumbnailer(QStringLiteral("text/plain"), copyingScript(cache, cache.uriOf("notes.txt")), QStringLiteral("a"));
	cache.makeThumbnailerOutput(128);

	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOrExtractWithoutStoring).value().width() == 128);
}

TEST_CASE("A thumbnail made without storing leaves the cache as it was; CacheOnly runs no thumbnailer", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("notes.txt"));
	const QByteArray uri = cache.uriOf("notes.txt");
	cache.installThumbnailer(QStringLiteral("text/plain"), copyingScript(cache, uri));
	cache.makeThumbnailerOutput(128);

	CHECK(!systemThumbnail(file, 128, ThumbnailSource::CacheOnly).has_value());
	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOrExtractWithoutStoring).value().width() == 128);
	CHECK(!QFileInfo::exists(cache.cachePath(uri, QStringLiteral("normal"))));
}

TEST_CASE("A symlink in a folder the sandbox hides gets the thumbnail of the file it leads to", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("notes.txt"));
	cache.installThumbnailer(QStringLiteral("text/plain"), QStringLiteral("[ -f \"$2\" ] || exit 1\nexec cp \"%1/thumbnail-$1.png\" \"$4\"\n").arg(cache.path()));
	cache.makeThumbnailerOutput(128);

	// /tmp is the folder a sandboxed thumbnailer gets a private copy of
	const QTemporaryDir linkFolder{ QStringLiteral("/tmp/thumbnails-test-link-XXXXXX") };
	REQUIRE(linkFolder.isValid());
	const QString link = linkFolder.filePath(QStringLiteral("link.txt"));
	REQUIRE(QFile::link(file, link));

	CHECK(systemThumbnail(link, 128, ThumbnailSource::CacheOrExtractWithoutStoring).value().width() == 128);
}

TEST_CASE("A cancelled thumbnailer is killed", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("notes.txt"));
	cache.installThumbnailer(QStringLiteral("text/plain"), QStringLiteral("exec sleep 30\n"));

	std::atomic_bool cancelled{ false };
	std::thread canceller{ [&cancelled] {
		std::this_thread::sleep_for(std::chrono::milliseconds{ 300 });
		cancelled = true;
	} };

	QElapsedTimer elapsed;
	elapsed.start();
	const bool madeThumbnail = systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract, &cancelled).has_value();
	canceller.join();
	CHECK(!madeThumbnail);
	CHECK(elapsed.elapsed() < 5000);
	CHECK(!QFileInfo::exists(cache.failureRecordPath(cache.uriOf("notes.txt"))));
}

TEST_CASE("A file the thumbnailer fails on is recorded; no thumbnailer runs for it again until it changes", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("notes.txt"));
	const QByteArray uri = cache.uriOf("notes.txt");
	cache.installThumbnailer(QStringLiteral("text/plain"), QStringLiteral("exit 1\n"));
	cache.makeThumbnailerOutput(128);

	CHECK(!systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract).has_value());
	const QString record = cache.failureRecordPath(uri);
	const QImage recordImage{ record };
	REQUIRE(!recordImage.isNull());
	CHECK(recordImage.text(QStringLiteral("Thumb::URI")) == QString::fromUtf8(uri));
	CHECK(recordImage.text(QStringLiteral("Thumb::MTime")).toLongLong() == modificationTime(file));
	CHECK(QFileInfo{ record }.permissions() == (QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser));
	CHECK(QFileInfo{ QFileInfo{ record }.absolutePath() }.permissions() == (QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadUser | QFile::WriteUser | QFile::ExeUser));

	// A thumbnailer that would succeed now is not run
	cache.installThumbnailer(QStringLiteral("text/plain"), copyingScript(cache, uri));
	CHECK(!systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract).has_value());

	QFile changedFile{ file };
	REQUIRE(changedFile.open(QIODevice::ReadWrite));
	REQUIRE(changedFile.setFileTime(QFileInfo{ file }.lastModified().addSecs(60), QFileDevice::FileModificationTime));
	changedFile.close();
	CHECK(systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract).value().width() == 128);
}

TEST_CASE("A thumbnailer that succeeds without making an image is recorded as failed", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("notes.txt"));
	cache.installThumbnailer(QStringLiteral("text/plain"), QStringLiteral("exit 0\n"));

	CHECK(!systemThumbnail(file, 128, ThumbnailSource::CacheOrExtract).has_value());
	CHECK(QFileInfo::exists(cache.failureRecordPath(cache.uriOf("notes.txt"))));
}

TEST_CASE("A failure is not recorded without storing", "[thumbnails]")
{
	const ThumbnailCache cache;
	const QString file = cache.createFile(QStringLiteral("notes.txt"));
	const QByteArray uri = cache.uriOf("notes.txt");
	cache.installThumbnailer(QStringLiteral("text/plain"), QStringLiteral("exit 1\n"));

	CHECK(!systemThumbnail(file, 128, ThumbnailSource::CacheOrExtractWithoutStoring).has_value());
	CHECK(!QFileInfo::exists(cache.failureRecordPath(uri)));
}

#endif
