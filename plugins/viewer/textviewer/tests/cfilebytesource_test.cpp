#include "cfilebytesource.h"
#include "qtcore_helpers/catch_qt.hpp"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QFile>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

TEST_CASE("File source reads any part of the file", "[filebytesource]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	const QString path = dir.filePath("source");
	CHECK(!CFileByteSource::open(path));

	QFile file{ path };
	REQUIRE(file.open(QFile::WriteOnly));
	REQUIRE(file.write("0123456789") == 10);
	file.close();

	const auto source = CFileByteSource::open(path);
	REQUIRE(source);
	CHECK(source->size() == 10);
	CHECK(source->read(0, 10) == QByteArray{ "0123456789" });
	CHECK(source->read(7, 3) == QByteArray{ "789" });
	CHECK(source->read(10, 0) == QByteArray{});

	// The size stays what it was when the file was opened
	REQUIRE(QFile::resize(path, 5));
	CHECK(source->size() == 10);
	CHECK(!source->read(3, 4));
	CHECK(source->read(3, 2) == QByteArray{ "34" });
}
