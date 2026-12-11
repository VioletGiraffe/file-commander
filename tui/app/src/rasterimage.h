#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QString>
RESTORE_COMPILER_WARNINGS

// Null on failure, with the reason in errorText. Refuses SVG.
[[nodiscard]] QImage readRasterImage(const QString& path, QString& errorText);
