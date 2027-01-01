#pragma once

#include "plugininterface/cfileviewer.h"


// Submodule includes
#include "ctextencodingdetector.h"


#include <cstdint>
#include <memory>
#include <optional>

class CByteSource;
struct TextEncoding;

class CodeEditorViewOptions;
class CodeEditorWidget;
class CFindBar;
class CLightningFastViewerWidget;

class QAbstractScrollArea;
class QAction;
class QActionGroup;
class QLabel;
class QTextEdit;
class QVBoxLayout;

class CTextViewer final : public CFileViewer
{
public:
	CTextViewer() noexcept;
	~CTextViewer() override;

	void closeFile() override;

protected:
	QString tryLoadFile(const QString& path) override;
	// Shows the live view's context menu: the view's own items, then the viewer's menus
	bool eventFilter(QObject* watched, QEvent* event) override;

private:
	// Empties the view if its content is read from the open file
	void releaseOpenFile();

	bool asDetectedAutomatically(const QByteArray& fileData);
	bool asSystemDefault(const QByteArray& fileData);
	bool asAscii(const QByteArray& fileData);
	bool asUtf8(const QByteArray& fileData);
	bool asUtf16(const QByteArray& fileData);
	bool asHtml(const QByteArray& fileData);
	bool asMarkdown(const QByteArray& fileData);

	// Re-runs one of the text decoders above over the file already open, keeping the scroll position: the same content, read differently.
	// A file too large to load is read in the encoding of viewAsAction instead, or in the one detected if that is null.
	void redecodeCurrentFile(bool (CTextViewer::*decoder)(const QByteArray&), QAction* viewAsAction);
	void redecodeLargeFile(std::shared_ptr<const CByteSource> file, QAction* viewAsAction);
	// Null if the current file is small enough to load or cannot be opened: loading it then tells why. Enables rendering HTML and Markdown accordingly.
	[[nodiscard]] std::shared_ptr<const CByteSource> openIfTooLargeToLoad();
	void showTextFromDisk(std::shared_ptr<const CByteSource> file, const TextEncoding& encoding, QAction* viewAsAction);
	void renderCurrentFile(bool (CTextViewer::*renderer)(const QByteArray&));
	// Reads a large file from disk as it is viewed
	void viewCurrentFileAsHex();

	[[nodiscard]] std::optional<QByteArray> readSourceOrShowError();
	[[nodiscard]] std::optional<CTextEncodingDetector::DecodedText> decodeUnicodeText(const QByteArray& textData);

	[[nodiscard]] bool readSource(QByteArray& data) const;

	void encodingChanged(const QString& encoding, const QString& language = QString());

	// Applies to the rich and fast views; _viewOptions sets the source view's wrapping
	void setLineWrap(bool wrap);

private:
	// Source and Rich are separate widgets: rendering HTML and Markdown needs QTextEdit, and plain text is far cheaper without it
	enum class Mode {Lightning, Source, Rich};
	void setMode(Mode mode);

	// Null until the first load
	[[nodiscard]] QAbstractScrollArea* liveView() const;

	// In the source view, or in the fast viewer for a _fastViewerOnly file and for a text the source view would be slow to show
	void showText(const QString& text);

	// The place in view, as a position in the file, while _keepsFileOpen; otherwise 0. scrollOpenFileTo() returns to it in another encoding or in hex.
	[[nodiscard]] int64_t positionInOpenFile() const;
	void scrollOpenFileTo(int64_t position);

	void updateContentTypeLabel();

	// The View menu entry that shows a text in the encoding; null if none does
	[[nodiscard]] QAction* viewAsActionOf(const QString& encoding) const;
	void setViewAsAction(QAction* action);
	// Qt checks a clicked View menu entry before its handler runs, so a handler that fails must call this
	void updateViewAsCheck();

private:
	QString _sourceFilePath;
	QString _mimeType;
	bool _fastViewerOnly = false; // The file is binary
	bool _keepsFileOpen = false; // The content shown is read from the open file, as needed
	int64_t _contentStart = 0; // Of that content in the file: after a byte order mark
	// Where scrollOpenFileTo() was to scroll, and the top of the view it got to. Lines start elsewhere in another encoding,
	// so going on from the top of the view would move the text a little further with every switch.
	struct
	{
		int64_t position = 0;
		int64_t topPosition = 0;
	} _keptPosition;

	std::unique_ptr<CodeEditorWidget> _sourceView;
	std::unique_ptr<QTextEdit> _richView;
	QVBoxLayout* _layout = nullptr; // The live viewer above _findBar and the status bar
	CFindBar* _findBar = nullptr;
	QLabel* _encodingLabel = nullptr;
	QLabel* _contentTypeLabel = nullptr;
	QLabel* _fastModeLabel = nullptr; // While the fast viewer shows text
	QLabel* _detectionSkippedLabel = nullptr; // While binary content opened as Latin-1 is shown

	QActionGroup* _viewAsGroup = nullptr;
	QAction* _viewAsAction = nullptr; // The _viewAsGroup entry matching the displayed content
	QAction* _asciiAction = nullptr;
	QAction* _systemLocaleAction = nullptr;
	QAction* _utf8Action = nullptr;
	QAction* _utf16Action = nullptr;
	QAction* _hexAction = nullptr;
	QAction* _htmlAction = nullptr;
	QAction* _markdownAction = nullptr;
	CodeEditorViewOptions* _viewOptions = nullptr;

	std::unique_ptr<CLightningFastViewerWidget> _lightningViewer;

	Mode _currentMode = Mode::Source;
};
