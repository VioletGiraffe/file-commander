#pragma once

// Submodule includes
#include "text/ctextblockdecoder.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <optional>

class CByteSource;

struct DetectedEncoding
{
	CTextBlockDecoder decoder;
	qsizetype byteOrderMarkSize = 0; // The text starts after it
	QString name;
	QString language; // May be empty
};

// The encoding of a text too large to load, detected as CTextEncodingDetector::decodeWithLocaleFallback() does it, from parts spread over the whole.
// What the parts do not show is missed: a text whose only non-ASCII characters are elsewhere is UTF-8.
// nullopt for binary content, or when it cannot be read.
[[nodiscard]] std::optional<DetectedEncoding> detectEncodingFromSamples(const CByteSource& bytes);
