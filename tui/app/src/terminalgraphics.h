#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArrayView>
#include <QSize>
RESTORE_COMPILER_WARNINGS

#include <optional>

// What the terminal can draw besides text
struct TerminalGraphics
{
	bool sixel = false;
	QSize cellSize; // In pixels. Empty when unknown.
};

// Asks the terminal, and waits up to a second for the answers. Keys pressed meanwhile are lost.
// Must be called before the application is constructed: Turbo Vision would read the answers as keys.
// On Windows, finds nothing: Turbo Vision draws through the console there.
void detectTerminalGraphics();
// No Sixel before detectTerminalGraphics() finds it; the cell size is never empty with it
[[nodiscard]] const TerminalGraphics& terminalGraphics() noexcept;

// Nullopt until the last answer, which practically every terminal gives, has arrived
[[nodiscard]] std::optional<TerminalGraphics> terminalGraphicsFrom(QByteArrayView answers);
