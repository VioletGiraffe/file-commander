#pragma once

// Submodule includes
#include "fileoperations/usermessage.h"


// Installs the terminal command fcterm, a link to this copy's terminal UI, and returns the message about the outcome.
// Linux, FreeBSD and macOS only. Main thread only: on macOS it can block on the system's credentials dialog.
[[nodiscard]] UserMessage installTerminalCommand();
