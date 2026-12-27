#include "readmetext.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QByteArray>
#include <QFile>
#include <QStringEncoder>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <optional>

namespace {

// Of a file with this content
[[nodiscard]] std::optional<ReadmeText> readBack(const QByteArray& content, const qsizetype maxBytes = 1000)
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	QFile file{ dir.filePath("README") };
	REQUIRE(file.open(QFile::WriteOnly));
	REQUIRE(file.write(content) == content.size());
	file.close();
	return readReadme(file.fileName(), maxBytes);
}

const QString sample = QStringLiteral("Привіт\nсвіт");

}

TEST_CASE("Readme: text is decoded by its BOM or as UTF-8", "[readme]")
{
	const auto utf8 = readBack(sample.toUtf8());
	REQUIRE(utf8);
	CHECK(utf8->text == sample);
	CHECK(!utf8->truncated);

	for (const auto encoding : { QStringConverter::Utf8, QStringConverter::Utf16LE, QStringConverter::Utf16BE })
	{
		QStringEncoder encoder{ encoding, QStringConverter::Flag::WriteBom };
		const auto withBom = readBack(encoder(sample));
		REQUIRE(withBom);
		CHECK(withBom->text == sample);
	}
}

TEST_CASE("Readme: text that is not UTF-8 is decoded as the system's encoding", "[readme]")
{
	// The last one could be the start of a longer character
	for (const QByteArray& content : { QByteArrayLiteral("caf\xE9 au lait"), QByteArrayLiteral("caf\xE9") })
	{
		const auto readme = readBack(content);
		REQUIRE(readme);
		CHECK(readme->text == QString::fromLocal8Bit(content));
	}
}

TEST_CASE("Readme: a long file is cut at a line break", "[readme]")
{
	// The limit falls inside the last character
	const QByteArray content = QStringLiteral("one\ntwo\nдва").toUtf8();
	const auto cut = readBack(content, content.size() - 1);
	REQUIRE(cut);
	CHECK(cut->text == "one\ntwo");
	CHECK(cut->truncated);

	const auto whole = readBack(content, content.size());
	REQUIRE(whole);
	CHECK(whole->text == QString::fromUtf8(content));
	CHECK(!whole->truncated);

	const auto withoutLineBreaks = readBack("abcdef", 3);
	REQUIRE(withoutLineBreaks);
	CHECK(withoutLineBreaks->text == "abc");
	CHECK(withoutLineBreaks->truncated);
}

TEST_CASE("Readme: an empty file is read and a missing one is not", "[readme]")
{
	const auto empty = readBack({});
	REQUIRE(empty);
	CHECK(empty->text.isEmpty());
	CHECK(!empty->truncated);

	const QTemporaryDir dir;
	CHECK(!readReadme(dir.filePath("missing"), 1000));
}
