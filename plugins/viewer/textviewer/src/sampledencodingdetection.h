#pragma once

// Submodule includes
#include "text/ctextblockdecoder.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QString>
#include <QStringConverter>
RESTORE_COMPILER_WARNINGS

#include <optional>

class CByteSource;
class QTextCodec;

// How to read a text that is too large to load
struct TextEncoding
{
	CTextBlockDecoder decoder;
	qsizetype byteOrderMarkSize = 0; // The text starts after it
	QString name;
	QString language; // May be empty
};

// The encoding of a text too large to load, detected as CTextEncodingDetector::decodeWithLocaleFallback() does it, from parts spread over the whole.
// What the parts do not show is missed: a text whose only non-ASCII characters are elsewhere is UTF-8.
// nullopt for binary content, or when it cannot be read.
[[nodiscard]] std::optional<TextEncoding> detectEncodingFromSamples(const CByteSource& bytes);
// UTF-16 in the byte order that utf16ByteOrder() finds in such parts
[[nodiscard]] TextEncoding utf16EncodingFromSamples(const CByteSource& bytes);
// The codec's encoding. Checks whether the text starts with a byte order mark in it. Not for the codecs "UTF-16" and "UTF-32": see blockDecoderOf().
[[nodiscard]] TextEncoding encodingOf(const QTextCodec& codec, const CByteSource& bytes);

// The byte order of a UTF-16 text: as its byte order mark tells, otherwise the layout of its NUL bytes, otherwise the host's
[[nodiscard]] QStringConverter::Encoding utf16ByteOrder(const QByteArray& text);
