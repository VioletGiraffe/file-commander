#include "sampledencodingdetection.h"
#include "codecblockdecoder.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "ctextencodingdetector.h"
#include "text/cbytesource.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QByteArrayView>
#include <QTextCodec>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <bit>
#include <cstdint>
#include <string_view>
#include <utility>

static constexpr int64_t charBytes = CTextBlockDecoder::maxCharBytes;

static constexpr int64_t partCount = 8;
static constexpr int64_t partSize = 64 * 1024;
static_assert(partSize % charBytes == 0); // Detection of UTF-16 and UTF-32 without a byte order mark relies on the position of a character's bytes

namespace {

struct Samples
{
	QByteArray bytes;
	QByteArray wholeUtf8Characters; // The same without the characters cut at the ends of a part, should it be UTF-8
};

} // namespace

static std::optional<Samples> readSamples(const CByteSource& source)
{
	const int64_t size = source.size();
	if (size <= partCount * partSize)
	{
		const std::optional<QByteArray> bytes = source.read(0, size);
		return bytes ? std::optional{ Samples{ *bytes, *bytes } } : std::nullopt;
	}

	const CTextBlockDecoder utf8{ CTextBlockDecoder::Unicode::Utf8 };
	Samples samples;
	for (int64_t part = 0; part < partCount; ++part)
	{
		const int64_t start = (size - partSize) * part / (partCount - 1) / charBytes * charBytes;
		const int64_t blockStart = std::max<int64_t>(start - charBytes, 0);
		const int64_t blockEnd = std::min(start + partSize + charBytes, size);
		const std::optional<QByteArray> block = source.read(blockStart, blockEnd - blockStart);
		if (!block)
			return std::nullopt;

		const auto startInBlock = static_cast<qsizetype>(start - blockStart);
		samples.bytes += QByteArrayView{ *block }.sliced(startInBlock, partSize);
		const qsizetype wholeStart = utf8.boundaryAtOrAfter(*block, startInBlock);
		const qsizetype wholeEnd = utf8.boundaryAtOrAfter(*block, startInBlock + partSize);
		samples.wholeUtf8Characters += QByteArrayView{ *block }.sliced(wholeStart, wholeEnd - wholeStart);
	}
	return samples;
}

TextEncoding encodingOf(const QTextCodec& codec, const CByteSource& bytes)
{
	TextEncoding encoding{ .decoder = blockDecoderOf(codec), .name = QString::fromLatin1(codec.name()) };
	const QByteArray firstBytes = bytes.read(0, std::min(bytes.size(), charBytes)).value_or(QByteArray{});
	QString firstCharacters;
	encoding.decoder.appendDecoded(firstBytes, firstCharacters);
	if (firstCharacters.startsWith(QChar{ QChar::ByteOrderMark }))
		encoding.byteOrderMarkSize = encoding.decoder.byteLength(firstBytes, 1);
	return encoding;
}

static std::optional<TextEncoding> encodingNamed(const QString& name, const QString& language, const CByteSource& bytes)
{
	const QTextCodec* const codec = QTextCodec::codecForName(name.toLatin1());
	assert_and_return_r(codec, std::nullopt);
	TextEncoding encoding = encodingOf(*codec, bytes);
	encoding.name = name;
	encoding.language = language;
	return encoding;
}

std::optional<TextEncoding> detectEncodingFromSamples(const CByteSource& bytes)
{
	const std::optional<Samples> samples = readSamples(bytes);
	if (!samples)
		return std::nullopt;

	const QByteArray firstBytes = samples->bytes.first(std::min<qsizetype>(samples->bytes.size(), charBytes));
	if (const auto byteOrderMark = CTextEncodingDetector::decodeUtfBom(firstBytes); !byteOrderMark.encoding.isEmpty())
		return encodingNamed(byteOrderMark.encoding, {}, bytes);

	const bool hasNulBytes = isBinary(samples->bytes);
	const auto detected = CTextEncodingDetector::decode(hasNulBytes ? samples->bytes : samples->wholeUtf8Characters);
	if (!detected.encoding.isEmpty())
		return encodingNamed(detected.encoding, detected.language, bytes);
	if (hasNulBytes)
		return std::nullopt;

	const QTextCodec* const localeCodec = QTextCodec::codecForLocale();
	assert_and_return_r(localeCodec, std::nullopt);
	return encodingOf(*localeCodec, bytes);
}

TextEncoding utf16EncodingFromSamples(const CByteSource& bytes)
{
	const std::optional<Samples> samples = readSamples(bytes);
	const QStringConverter::Encoding byteOrder = utf16ByteOrder(samples ? samples->bytes : QByteArray{});
	const QTextCodec* const codec = QTextCodec::codecForName(QStringConverter::nameForEncoding(byteOrder));
	assert_r(codec); // Qt always has it
	return encodingOf(*codec, bytes);
}

QStringConverter::Encoding utf16ByteOrder(const QByteArray& text)
{
	if (text.startsWith("\xFF\xFE"))
		return QStringConverter::Utf16LE;
	if (text.startsWith("\xFE\xFF"))
		return QStringConverter::Utf16BE;
	if (const char* const wideEncoding = CTextEncodingDetector::wideEncodingFromNulLayout(text))
		return std::string_view{ wideEncoding }.ends_with("BE") ? QStringConverter::Utf16BE : QStringConverter::Utf16LE;
	return std::endian::native == std::endian::big ? QStringConverter::Utf16BE : QStringConverter::Utf16LE;
}
