#pragma once

#include "plugininterface/cfileviewer.h"


// Submodule includes
#include "ctextencodingdetector.h"


#include <memory>
#include <optional>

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

	// Re-runs one of the text decoders above over the file already open, keeping the scroll position: the same content, read differently
	void redecodeCurrentFile(bool (CTextViewer::*decoder)(const QByteArray&));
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

	void updateContentTypeLabel();

	void setViewAsAction(QAction* action);
	// Qt checks a clicked View menu entry before its handler runs, so a handler that fails must call this
	void updateViewAsCheck();

private:
	QString _sourceFilePath;
	QString _mimeType;
	bool _fastViewerOnly = false; // The file is binary or very large
	bool _keepsFileOpen = false; // The content shown is read from the open file, as needed

	std::unique_ptr<CodeEditorWidget> _sourceView;
	std::unique_ptr<QTextEdit> _richView;
	QVBoxLayout* _layout = nullptr; // The live viewer above _findBar and the status bar
	CFindBar* _findBar = nullptr;
	QLabel* _encodingLabel = nullptr;
	QLabel* _contentTypeLabel = nullptr;
	QLabel* _fastModeLabel = nullptr; // While the fast viewer shows text
	QLabel* _detectionSkippedLabel = nullptr; // While the content loaded without encoding detection is shown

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
