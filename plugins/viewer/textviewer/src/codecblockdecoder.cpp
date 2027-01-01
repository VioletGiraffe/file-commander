#include "codecblockdecoder.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QChar>
#include <QString>
#include <QTextCodec>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using Unicode = CTextBlockDecoder::Unicode;

static constexpr char16_t noCharacter = QChar::ReplacementCharacter;

static std::optional<Unicode> unicodeEncodingOf(const QTextCodec& codec)
{
	switch (codec.mibEnum()) // IANA's numbers
	{
	case 106: return Unicode::Utf8;
	case 1013: return Unicode::Utf16BE;
	case 1014: return Unicode::Utf16LE;
	case 1018: return Unicode::Utf32BE;
	case 1019: return Unicode::Utf32LE;
	default: break;
	}

	// Windows can have UTF-8 as its code page, whose codec has no number
	static const QString sample = QStringLiteral("я漢😀");
	return codec.toUnicode(sample.toUtf8()) == sample ? std::optional{ Unicode::Utf8 } : std::nullopt;
}

CTextBlockDecoder blockDecoderOf(const QTextCodec& codec)
{
	if (const std::optional<Unicode> unicode = unicodeEncodingOf(codec))
		return CTextBlockDecoder{ *unicode };

	const auto characterOf = [&codec](const QByteArray& bytes) {
		const QString text = codec.toUnicode(bytes);
		return text.size() == 1 ? text.front().unicode() : noCharacter;
	};

	const auto table = std::make_shared<CTextBlockDecoder::DoubleByteTable>();
	QByteArray allBytes;
	for (int byte = 0; byte < 256; ++byte)
	{
		allBytes += static_cast<char>(byte);
		table->singleBytes[static_cast<size_t>(byte)] = characterOf(QByteArray{ 1, static_cast<char>(byte) });
	}

	table->singleBytes[0] = u'\0'; // The codec of Windows' code page drops a NUL at the end

	if (codec.toUnicode(allBytes).size() == allBytes.size()) // No byte makes a character with the one after it
		return CTextBlockDecoder{ table->singleBytes };

	for (int leadByte = 0x80; leadByte < 256; ++leadByte)
	{
		std::vector<char16_t> characters(256, noCharacter);
		QByteArray bytes{ 2, static_cast<char>(leadByte) };
		for (int secondByte = 1; secondByte < 256; ++secondByte) // Never NUL: the dropped one would make any byte a lead byte
		{
			bytes[1] = static_cast<char>(secondByte);
			characters[static_cast<size_t>(secondByte)] = characterOf(bytes);
		}

		if (std::ranges::any_of(characters, [](char16_t ch) { return ch != noCharacter; }))
			table->afterLeadByte[static_cast<size_t>(leadByte)] = std::move(characters);
	}
	return CTextBlockDecoder{ table };
}
