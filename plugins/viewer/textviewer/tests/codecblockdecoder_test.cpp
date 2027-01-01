#include "codecblockdecoder.h"
#include "qtcore_helpers/catch_qt.hpp"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QString>
#include <QTextCodec>
RESTORE_COMPILER_WARNINGS

#include <tuple>

static QString decoded(const CTextBlockDecoder& decoder, const QByteArray& bytes)
{
	QString text;
	decoder.appendDecoded(bytes, text);
	return text;
}

TEST_CASE("Block decoder of a codec reads what the codec wrote", "[codecblockdecoder]")
{
	const auto [name, text] = GENERATE(table<const char*, QString>({
		{ "UTF-8", QStringLiteral("я漢😀") },
		{ "UTF-16LE", QStringLiteral("я漢😀") },
		{ "UTF-16BE", QStringLiteral("я漢😀") },
		{ "UTF-32LE", QStringLiteral("я漢😀") },
		{ "UTF-32BE", QStringLiteral("я漢😀") },
		{ "Windows-1251", QStringLiteral("Съешь же ещё этих мягких булок №1") },
		{ "KOI8-R", QStringLiteral("Съешь же ещё этих мягких булок") },
		{ "Windows-1252", QStringLiteral("Falsches Üben von Xylophonmusik quält: 5 €") },
		{ "GBK", QStringLiteral("中文 text 鏡花水月") },
		{ "Big5", QStringLiteral("中文 text 功能許可") }, // The second byte of some of these is an ASCII backslash
		{ "Shift_JIS", QStringLiteral("日本語 text ソース表示 ｶﾅ") }, // The same here; the last two take one byte each
		{ "EUC-KR", QStringLiteral("한국어 text 문자열") },
	}));
	INFO(name);
	const QTextCodec* const codec = QTextCodec::codecForName(name);
	REQUIRE(codec);

	QTextCodec::ConverterState withoutByteOrderMark{ QTextCodec::IgnoreHeader };
	const QByteArray bytes = codec->fromUnicode(text.constData(), static_cast<int>(text.size()), &withoutByteOrderMark);
	CHECK(decoded(blockDecoderOf(*codec), bytes) == text);
}

TEST_CASE("Block decoder of the system locale's codec reads ASCII", "[codecblockdecoder]")
{
	const QTextCodec* const codec = QTextCodec::codecForLocale();
	REQUIRE(codec);
	const QByteArray ascii{ "ASCII text\n\0", 12 };
	CHECK(decoded(blockDecoderOf(*codec), ascii) == QString::fromLatin1(ascii));
}
