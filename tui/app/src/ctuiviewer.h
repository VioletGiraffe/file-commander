#pragma once

#include "compiler/compiler_warnings_control.h"

#define Uses_TGroup
#define Uses_TWindow
DISABLE_COMPILER_WARNINGS
#include <tvision/tv.h>
#include <QByteArray>
#include <QString>
RESTORE_COMPILER_WARNINGS

class CTuiImageContent;
class CTuiViewerContent;
class CTuiViewerStatusLine;
class TScrollBar;
enum class Panel;
struct SearchSpec;

// The viewer's help context: the hint row and the key bar show the viewer's keys while it is open
inline constexpr ushort hcViewer = 1000;

// The viewer's commands, which its keys and the items of the hint row and the key bar send
inline constexpr ushort cmFindInViewer = 2400, cmFindNextInViewer = 2401, cmFindPreviousInViewer = 2402, cmToggleLineWrap = 2403, cmFirstViewAs = 2404;

// In the order of their keys: 1 to 6 as in the GUI's text viewer, then 7
enum class ViewAs : ushort { DetectedEncoding, Latin1, SystemLocale, Utf8, Utf16, Hex, Image };
inline constexpr int viewAsCount = (int)ViewAs::Image + 1;

// The command that shows the file as viewAs
[[nodiscard]] constexpr ushort cmViewAs(const ViewAs viewAs) noexcept
{
	return (ushort)(cmFirstViewAs + (ushort)viewAs);
}

// Draws the images that show, over their glyphs, on a terminal with Sixel. Does nothing on another.
// Must be called on every pass of the event loop, modal ones included: it also notices when something covers an image.
void drawDueSixelImages();
// Must be called after the terminal's screen was cleared: Turbo Vision redraws only the text
void redrawSixelImages();

// Shows the file over the panels and the menu bar until Esc closes it. A file that cannot be read gets a message instead.
void viewFile(const QString& filePath);

// A file's image, text or bytes above a status row: how the file is shown, the last command's outcome and the position
class CTuiFileView final : public TGroup
{
public:
	// The scroll bar is the owner's, on its frame
	CTuiFileView(const TRect& bounds, TScrollBar* verticalScrollBar);

	// As an image when it has an image type's extension and decodes as an image, else as text in the encoding detected, from the start.
	// data: the file's bytes, or the first part of them; the image is read from the file. note: about data, for the status row unless the image shows; empty for none.
	void showFile(const QString& filePath, QByteArray data, QString note = {});
	// No content, and the message in the status row
	void showError(QString message);
	// Says so when the file is not text in that encoding, or not an image. Image decodes the file whatever its extension.
	void showAs(ViewAs viewAs);
	// True, with a message in the status row, while the image shows: text commands do not apply to it
	[[nodiscard]] bool refusedForImage();
	void toggleWrap();
	void find(const SearchSpec& search, bool backward);

private:
	[[nodiscard]] bool imageShown() const;
	// Gives _imageContent the file's image, if any. Returns the format that recognized the content; empty when none did.
	QByteArray readImage(const QString& filePath);
	void showImageContent(bool image);
	void updateStatusLine();

private:
	CTuiViewerContent* _content; // Owned by this group
	CTuiImageContent* _imageContent; // Owned by this group; hidden unless the image shows
	CTuiViewerStatusLine* _statusLine; // Owned by this group
	TScrollBar* const _verticalScrollBar; // Hidden while the image shows
	QByteArray _pendingTextData; // The bytes _content receives when the view first switches from the image to text
	QString _imageDescription; // Format and size, for the status row; empty without an image
	QString _imageError; // Why the file has no image to show
	QString _unreadImagePath; // A file without an image type's extension, decoded only when Image is chosen
	QString _message; // The last command's outcome
	bool _unreadable = false; // showError() emptied the view: the status row shows only its message
};

// Quick view reads at most this much of a file for its text and bytes; an image is read whole
inline constexpr qint64 quickViewMaxBytes = 20 * 1024 * 1024;

// A file over one side's panel. It never takes the focus: the mouse wheel and its scroll bar scroll it.
class CTuiQuickView final : public TWindow
{
public:
	CTuiQuickView(TPoint desktopSize, Panel side);

	// Takes the panel's bounds
	void calcBounds(TRect& bounds, TPoint delta) override;
	void handleEvent(TEvent& event) override;
	TPalette& getPalette() const override;

	[[nodiscard]] Panel side() const noexcept { return _side; }
	// The file already shown is not read again
	void showFile(const QString& filePath);

private:
	CTuiFileView* _fileView; // Owned by this window
	const Panel _side;
	QString _filePath;
};
