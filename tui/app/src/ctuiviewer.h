#pragma once

#include "compiler/compiler_warnings_control.h"

#define Uses_TGroup
#define Uses_TWindow
DISABLE_COMPILER_WARNINGS
#include <tvision/tv.h>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <optional>

class CTuiImageContent;
class CTuiViewerContent;
class CTuiViewerStatusLine;
class TScrollBar;
enum class Panel;
struct RasterImage;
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

// Shows the images made in the background, and draws those in Sixel.
// Must be called on every pass of the event loop, modal ones included: it also notices when something covers an image.
void updateImageViews();
// Must be called after the terminal's screen was cleared: Turbo Vision redraws only the text
void redrawSixelImages();
// Must be called before the application ends. Waits for an image being read.
void stopLoadingImages();

// Shows the file over the panels and the menu bar until Esc closes it. A file that cannot be read gets a message instead.
void viewFile(const QString& filePath);

// A file's image, text or bytes above a status row: how the file is shown, the last command's outcome and the position
class CTuiFileView final : public TGroup
{
public:
	// The scroll bar is the owner's, on its frame
	CTuiFileView(const TRect& bounds, TScrollBar* verticalScrollBar);

	// As an image when it has an image type's extension and decodes as an image, else as text in the encoding detected, from the start.
	// An image is read in the background: until it shows, the last file's contents stay.
	// maxBytes: how much of a file to show as text or bytes; an image is read whole.
	void showFile(const QString& filePath, std::optional<qint64> maxBytes = {});
	// Says so when the file is not text in that encoding, or not an image. Image decodes the file whatever its extension.
	void showAs(ViewAs viewAs);
	// True, with a message in the status row, while the image shows: text commands do not apply to it
	[[nodiscard]] bool refusedForImage();
	void toggleWrap();
	void find(const SearchSpec& search, bool backward);

private:
	[[nodiscard]] bool imageShown() const;
	// The screen shows the last file, or nothing yet, until the image has been read
	[[nodiscard]] bool waitingForImage() const;
	// Gives _content the file's bytes. Returns the error, empty on success. Throws std::bad_alloc if they do not fit into memory.
	[[nodiscard]] QString loadBytes();
	// The same for an image's file. Returns also a lack of memory as the error.
	[[nodiscard]] QString loadBytesOfImage();
	void readImage();
	void onImageRead(const RasterImage& read);
	// Empties the view, leaving the message for the status row
	void showError(QString message);
	void showImageContent(bool image);
	void updateStatusLine();

private:
	CTuiViewerContent* _content; // Owned by this group
	CTuiImageContent* _imageContent; // Owned by this group; hidden unless the image shows
	CTuiViewerStatusLine* _statusLine; // Owned by this group
	TScrollBar* const _verticalScrollBar; // Hidden while the image shows
	QString _filePath;
	std::optional<qint64> _maxBytes;
	bool _bytesLoaded = false; // _content has the file's bytes, not the last file's
	enum class ImageState { NotRead, BeingRead, Read, Unreadable } _imageState = ImageState::NotRead;
	bool _showImageOnceRead = false; // Unless another view was chosen meanwhile
	QString _imageDescription; // Format and size, for the status row
	QString _imageError; // Why the file has no image to show, or nothing at all
	QString _message; // The last command's outcome
	bool _unreadable = false; // showError() emptied the view: the status row shows only _imageError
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
