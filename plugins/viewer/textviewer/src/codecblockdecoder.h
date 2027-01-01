#pragma once

// Submodule includes
#include "text/ctextblockdecoder.h"


class QTextCodec;

// Decodes parts of a text as the codec decodes the whole of it. Not for the codecs "UTF-16" and "UTF-32", which take the byte order from the text.
// Outside of Unicode encodings, a character of more than two bytes or of two UTF-16 units is malformed: rare ones in GB18030, EUC-JP and Big5-HKSCS.
[[nodiscard]] CTextBlockDecoder blockDecoderOf(const QTextCodec& codec);
