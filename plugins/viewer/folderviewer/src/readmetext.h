#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <optional>

struct ReadmeText
{
	QString text;
	bool truncated = false; // The file is larger than maxBytes
};

// Reads the file up to its last line break within maxBytes. Empty if the file cannot be read.
// Encoding: a BOM's, else UTF-8, else the system's for text that is not valid UTF-8.
[[nodiscard]] std::optional<ReadmeText> readReadme(const QString& path, qsizetype maxBytes);
