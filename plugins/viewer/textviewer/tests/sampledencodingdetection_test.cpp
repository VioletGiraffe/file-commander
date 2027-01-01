#include "sampledencodingdetection.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "text/cbytesource.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QString>
#include <QStringEncoder>
#include <QTextCodec>
RESTORE_COMPILER_WARNINGS

#include <memory>
#include <optional>

namespace {

constexpr qsizetype MB = 1024 * 1024;

const QString russianText = QStringLiteral("Все счастливые семьи похожи друг на друга, каждая несчастливая семья несчастлива по-своему. Всё смешалось в доме. "
	"Жена узнала, что муж был в связи с бывшею в их доме гувернанткой, и объявила мужу, что не может жить с ним в одном доме.\n");

QByteArray repeated(const QByteArray& bytes, qsizetype size)
{
	return bytes.repeated(size / bytes.size() + 1);
}

std::optional<TextEncoding> detect(const QByteArray& bytes)
{
	return detectEncodingFromSamples(CByteArraySource{ bytes });
}

QString decoded(const TextEncoding& encoding, const QByteArray& bytes)
{
	const COffsetByteSource source{ std::make_shared<CByteArraySource>(bytes), encoding.byteOrderMarkSize };
	QString text;
	encoding.decoder.appendDecoded(source.read(0, source.size()).value(), text);
	return text;
}

class UnreadableSource final : public CByteSource
{
public:
	int64_t size() const override { return 30 * MB; }
	std::optional<QByteArray> read(int64_t, int64_t) const override { return std::nullopt; }
};

} // namespace

TEST_CASE("An 8-bit encoding is detected past a start in ASCII", "[sampledencodingdetection]")
{
	const QByteArray cyrillic = QTextCodec::codecForName("Windows-1251")->fromUnicode(russianText);
	const auto encoding = detect(QByteArray{ 2 * MB, '-' } + repeated(cyrillic, 2 * MB));
	REQUIRE(encoding);
	CHECK(encoding->name.compare(QStringLiteral("Windows-1251"), Qt::CaseInsensitive) == 0);
	CHECK(encoding->language == QStringLiteral("Russian"));
	CHECK(decoded(*encoding, cyrillic) == russianText);
}

TEST_CASE("UTF-8 is detected wherever the samples cut its characters", "[sampledencodingdetection]")
{
	const QByteArray shift{ GENERATE(0, 1, 2, 3), 'x' };
	const QByteArray character = GENERATE(QByteArray{ "я" }, QByteArray{ "漢" }, QByteArray{ "😀" });
	INFO(character << " after " << shift.size());
	const auto encoding = detect(shift + repeated(character, 3 * MB));
	REQUIRE(encoding);
	CHECK(encoding->name == QStringLiteral("UTF-8"));
}

TEST_CASE("UTF-16 and UTF-32 are detected without a byte order mark", "[sampledencodingdetection]")
{
	const auto qtEncoding = GENERATE(QStringConverter::Utf16LE, QStringConverter::Utf16BE, QStringConverter::Utf32LE, QStringConverter::Utf32BE);
	QStringEncoder encoder{ qtEncoding, QStringConverter::Flag::Default };
	const QByteArray bytes = encoder.encode(russianText);
	const auto encoding = detect(repeated(bytes, 3 * MB));
	REQUIRE(encoding);
	CHECK(encoding->name == QLatin1String{ QStringConverter::nameForEncoding(qtEncoding) });
	CHECK(encoding->byteOrderMarkSize == 0);
	CHECK(decoded(*encoding, bytes) == russianText);
}

TEST_CASE("A byte order mark tells the encoding and is not part of the text", "[sampledencodingdetection]")
{
	const auto qtEncoding = GENERATE(QStringConverter::Utf8, QStringConverter::Utf16LE, QStringConverter::Utf16BE, QStringConverter::Utf32LE, QStringConverter::Utf32BE);
	const qsizetype size = GENERATE(qsizetype{ 1 }, 3 * MB);
	QStringEncoder encoder{ qtEncoding, QStringConverter::Flag::WriteBom };
	const QString text = russianText.repeated(size / russianText.size() + 1);
	const QByteArray bytes = encoder.encode(text);
	const auto encoding = detect(bytes);
	REQUIRE(encoding);
	CHECK(encoding->name == QLatin1String{ QStringConverter::nameForEncoding(qtEncoding) });
	CHECK(decoded(*encoding, bytes) == text);
}

TEST_CASE("Binary and unreadable content have no encoding", "[sampledencodingdetection]")
{
	CHECK(!detect(repeated(QByteArray{ "\x7F" "ELF\x02\x01\x00\xFF\x03", 9 }, 3 * MB)));
	CHECK(!detectEncodingFromSamples(UnreadableSource{}));
}

TEST_CASE("Text in no plausible encoding is read in the system locale's", "[sampledencodingdetection]")
{
	const auto encoding = detect(repeated("\x95\x96\x97 ", 3 * MB));
	REQUIRE(encoding);
	CHECK(encoding->name == QString::fromLatin1(QTextCodec::codecForLocale()->name()));
}

TEST_CASE("The byte order of UTF-16 is told by its mark or its NUL bytes", "[sampledencodingdetection]")
{
	const auto qtEncoding = GENERATE(QStringConverter::Utf16LE, QStringConverter::Utf16BE);
	const auto flag = GENERATE(QStringConverter::Flag::Default, QStringConverter::Flag::WriteBom);
	QStringEncoder encoder{ qtEncoding, flag };
	const QString text = russianText.repeated(10'000);
	const QByteArray bytes = encoder.encode(text);
	CHECK(utf16ByteOrder(bytes) == qtEncoding);

	const TextEncoding encoding = utf16EncodingFromSamples(CByteArraySource{ bytes });
	CHECK(encoding.byteOrderMarkSize == (flag == QStringConverter::Flag::WriteBom ? 2 : 0));
	CHECK(decoded(encoding, bytes) == text);

	// Without a clue, in either
	CHECK(utf16ByteOrder({}) == utf16ByteOrder("no UTF-16"));
	CHECK(utf16EncodingFromSamples(UnreadableSource{}).byteOrderMarkSize == 0);
}

TEST_CASE("The byte order mark is found in the encoding of a codec", "[sampledencodingdetection]")
{
	const CByteArraySource source{ "\xEF\xBB\xBFtext" };
	CHECK(encodingOf(*QTextCodec::codecForName("UTF-8"), source).byteOrderMarkSize == 3);
	CHECK(encodingOf(*QTextCodec::codecForName("Windows-1251"), source).byteOrderMarkSize == 0);
	CHECK(encodingOf(*QTextCodec::codecForName("UTF-8"), CByteArraySource{ QByteArray{} }).byteOrderMarkSize == 0);
}
