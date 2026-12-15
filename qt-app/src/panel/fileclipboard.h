#pragma once

#include "cfilesystemobject.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "fileoperations/usermessage.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
#include <qnamespace.h>
RESTORE_COMPILER_WARNINGS

#include <optional>
#include <vector>

class QMimeData;

// Puts the files on the clipboard: through the shell on Windows, as file URLs elsewhere
// cut: a paste moves them instead of copying.
// False when the files were not put on the clipboard: possible only on Windows
[[nodiscard]] bool putFilesOnClipboard(const std::vector<CFileSystemObject>& files, bool cut);

#ifndef _WIN32
// A move for files that putFilesOnClipboard() put there cut, otherwise a copy
[[nodiscard]] Qt::DropAction clipboardFilesDropAction(const QMimeData& mimeData);
#endif

enum class ClipboardFileFormat { Png, Jpeg, Markdown, Html, PlainText };

// The formats a paste offers for saving the clipboard as a new file, the default first; specialPaste: Ctrl+Shift+V
// Empty when the clipboard holds files, or nothing to save. More than one: the user picks.
[[nodiscard]] std::vector<ClipboardFileFormat> clipboardFileFormats(const QMimeData& mimeData, bool specialPaste);

// Saves the clipboard in the folder as clipboard.<extension>, or clipboard_N.<extension> when that is taken
// Returns the message for the user on failure
[[nodiscard]] std::optional<UserMessage> saveClipboardAsNewFile(const QMimeData& mimeData, ClipboardFileFormat format, const QString& folderPath);
