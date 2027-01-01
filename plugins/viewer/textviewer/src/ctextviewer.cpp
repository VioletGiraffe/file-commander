#include "ctextviewer.h"
#include "cfilebytesource.h"
#include "sampledencodingdetection.h"

#include "settings.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "codeeditorviewoptions.h"
#include "codeeditorwidget.h"
#include "compiler/compiler_warnings_control.h"
#include "qtcore_helpers/qt_helpers.hpp"
#include "text/cbytesource.h"
#include "text/ctextblockdecoder.h"
#include "text/markdownimport.h"
#include "widgets/cfindbar.h"
#include "widgets/clightningfastviewer.h"
#include "widgets/searchinterfaces.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractScrollArea>
#include <QAction>
#include <QActionGroup>
#include <QContextMenuEvent>
#include <QFile>
#include <QFontMetricsF>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMimeDatabase>
#include <QPlainTextEdit>
#include <QPoint>
#include <QScrollBar>
#include <QStatusBar>
#include <QStringBuilder>
#include <QStringDecoder>
#include <QTextCodec>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextOption>
#include <QUrl>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

#include <memory>
#include <new>
#include <optional>
#include <utility>

// Larger HTML and Markdown files open as text
static constexpr int64_t maxSizeForRendering = 3'000'000;
// Larger files are read from disk as needed. The lines up to this size are counted at once.
static constexpr int64_t maxLoadedFileSize = 25'000'000;

[[nodiscard]] static TextEncoding latin1Encoding()
{
	return { .decoder = CTextBlockDecoder::latin1(), .name = QStringLiteral("ASCII") };
}

// A NUL byte alone does not mean binary: decode() reads BOM-less UTF-16 and UTF-32 out of NUL-carrying input and
// declines the rest, running detection on neither
[[nodiscard]] static inline bool isBinaryContent(const QByteArray& data)
{
	return isBinary(data) && CTextEncodingDetector::decode(data).text.isEmpty();
}

[[nodiscard]] static QString unreadableFileMessage(const QString& path)
{
	return CTextViewer::tr("Failed to load the file\n\n%1\n\nIt is inaccessible or doesn't exist.").arg(path);
}

CTextViewer::CTextViewer() noexcept
{
	setWindowIcon(QIcon{ QStringLiteral(":/main_icon") }); // A hosting window follows it

	_layout = new QVBoxLayout{ this };
	_layout->setContentsMargins(0, 0, 0, 0);
	_layout->setSpacing(0);

	_findBar = new CFindBar{
		CFindBar::Keys{ .find = QStringLiteral("Ctrl+F"), .findNext = QStringLiteral("F3"), .findPrevious = QStringLiteral("Shift+F3") },
		KEY_TEXT_VIEWER_FIND_ROOT
	};
	_layout->addWidget(_findBar);

	const auto addMenuAction = [this](QMenu* menu, const QString& text, const QString& shortcut, auto onTriggered) {
		QAction* const action = menu->addAction(text);
		action->setShortcut(QKeySequence{ shortcut });
		CR() = connect(action, &QAction::triggered, this, onTriggered);
		return action;
	};

	auto* const editMenu = new QMenu{ tr("&Edit"), this };
	editMenu->addActions(_findBar->findActions());
	addMenu(editMenu);

	auto* const viewMenu = new QMenu{ tr("&View"), this };
	addMenuAction(viewMenu, tr("Auto &Detect Encoding"), "1", [this] { redecodeCurrentFile(&CTextViewer::asDetectedAutomatically, nullptr); });

	_viewAsGroup = new QActionGroup{ this };
	const auto addViewAsAction = [&](const QString& text, const QString& shortcut, auto onTriggered) {
		QAction* const action = addMenuAction(viewMenu, text, shortcut, onTriggered);
		action->setCheckable(true);
		_viewAsGroup->addAction(action);
		return action;
	};

	_asciiAction = addViewAsAction(tr("&ASCII"), "2", [this] { redecodeCurrentFile(&CTextViewer::asAscii, _asciiAction); });
	_systemLocaleAction = addViewAsAction(tr("&System Locale"), "3", [this] { redecodeCurrentFile(&CTextViewer::asSystemDefault, _systemLocaleAction); });
	_utf8Action = addViewAsAction(tr("UTF-&8"), "4", [this] { redecodeCurrentFile(&CTextViewer::asUtf8, _utf8Action); });
	_utf16Action = addViewAsAction(tr("UTF-1&6"), "5", [this] { redecodeCurrentFile(&CTextViewer::asUtf16, _utf16Action); });
	_hexAction = addViewAsAction(tr("&Hex"), "6", [this] { viewCurrentFileAsHex(); });
	_htmlAction = addViewAsAction(tr("H&TML"), "7", [this] { renderCurrentFile(&CTextViewer::asHtml); });
	_markdownAction = addViewAsAction(tr("&Markdown"), "8", [this] { renderCurrentFile(&CTextViewer::asMarkdown); });

	viewMenu->addSeparator();
	_viewOptions = new CodeEditorViewOptions{ KEY_TEXT_VIEWER_VIEW_ROOT, this };
	_viewOptions->lineWrapAction()->setShortcut(QKeySequence{ QStringLiteral("Shift+W") });
	_viewOptions->showWhitespaceAction()->setShortcut(QKeySequence{ QStringLiteral("Shift+S") });
	CR() = connect(_viewOptions->lineWrapAction(), &QAction::toggled, this, &CTextViewer::setLineWrap);
	viewMenu->addActions(_viewOptions->actions());
	addMenu(viewMenu);

	_encodingLabel = new QLabel(this);
	_contentTypeLabel = new QLabel(this);
	_fastModeLabel = new QLabel(tr("Fast mode: no syntax highlighting"), this);
	_detectionSkippedLabel = new QLabel(tr("Encoding detection skipped: View > Auto Detect Encoding to run it"), this);
	for (QLabel* label : { _encodingLabel, _contentTypeLabel, _fastModeLabel, _detectionSkippedLabel })
		label->setContentsMargins(4, 0, 4, 0);

	auto* status = new QStatusBar{ this };
	status->setSizeGripEnabled(false);
	status->addWidget(_encodingLabel);
	status->addWidget(_contentTypeLabel);
	status->addWidget(_fastModeLabel);
	status->addWidget(_detectionSkippedLabel);
	_layout->addWidget(status);

	_fastModeLabel->hide();
	_detectionSkippedLabel->hide();
}

CTextViewer::~CTextViewer() = default;

void CTextViewer::closeFile()
{
	if (!_keepsFileOpen)
		return;

	releaseOpenFile();
	showLoadError(tr("The file was closed"));
}

void CTextViewer::releaseOpenFile()
{
	if (!_keepsFileOpen)
		return;

	setMode(Mode::Lightning); // Ends a search of the file
	_lightningViewer->setData(QByteArray{});
}

QString CTextViewer::tryLoadFile(const QString& path)
{
	releaseOpenFile(); // Not left to the new content: a failed load shows none, and the host no longer knows the old path
	_sourceFilePath = path;
	_mimeType = QMimeDatabase().mimeTypeForFile(_sourceFilePath, QMimeDatabase::MatchContent).name();
	_fastViewerOnly = false;
	_detectionSkippedLabel->hide();
	_keptPosition = {};

	try
	{
		if (std::shared_ptr<const CByteSource> file = openIfTooLargeToLoad())
		{
			// Binary content opens as Latin-1, as it does when loaded
			const std::optional<TextEncoding> detected = detectEncodingFromSamples(*file);
			showTextFromDisk(std::move(file), detected.value_or(latin1Encoding()), detected ? viewAsActionOf(detected->name) : _asciiAction);
			_detectionSkippedLabel->setVisible(!detected);
			return {};
		}

		QByteArray textData;
		if (!readSource(textData))
			return unreadableFileMessage(path);

		const auto decode = [&]() -> bool {
			const qsizetype dataSize = textData.size();

			// Binary content goes to the fast viewer as Latin-1: every byte maps to a character
			_fastViewerOnly = isBinaryContent(textData);
			if (_fastViewerOnly)
			{
				_detectionSkippedLabel->show();
				return asAscii(textData);
			}

			const bool canRender = dataSize <= maxSizeForRendering;

			if (canRender && (_sourceFilePath.endsWith(QStringLiteral(".htm"), Qt::CaseInsensitive) || _sourceFilePath.endsWith(QStringLiteral(".html"), Qt::CaseInsensitive)))
				return asHtml(textData);
			else if (canRender && _sourceFilePath.endsWith(".md", Qt::CaseInsensitive))
				return asMarkdown(textData);
			else if (_mimeType.contains("text") || _mimeType.isEmpty() || _mimeType.contains("octet-stream"))
				return asDetectedAutomatically(textData);
			else
				return asUtf8(textData) || asAscii(textData);
		};

		return decode() ? QString{} : tr("Failed to decode the file\n\n%1").arg(path);
	}
	catch (const std::bad_alloc&)
	{
		return tr("The file is too large to handle.");
	}
}

bool CTextViewer::asDetectedAutomatically(const QByteArray& fileData)
{
	const auto result = CTextEncodingDetector::decodeWithLocaleFallback(fileData);
	if (!result.text.isEmpty())
	{
		showText(result.text);

		encodingChanged(result.encoding, result.language);
		setViewAsAction(viewAsActionOf(result.encoding));
		return true;
	}

	if (asSystemDefault(fileData))
		return true;
	else
		return asAscii(fileData);
}

bool CTextViewer::asSystemDefault(const QByteArray& fileData)
{
	QTextCodec * codec = QTextCodec::codecForLocale();
	if (!codec)
		return false;

	const QString text = codec->toUnicode(fileData);
	showText(text);

	encodingChanged(codec->name());
	setViewAsAction(_systemLocaleAction);

	return true;
}

bool CTextViewer::asAscii(const QByteArray& fileData)
{
	const QString text = QString::fromLatin1(fileData);
	showText(text);

	encodingChanged("ASCII");
	setViewAsAction(_asciiAction);

	return true;
}

bool CTextViewer::asUtf8(const QByteArray& fileData)
{
	// A NUL byte is valid UTF-8, so the decoder accepts binary: decode() guards this the same way before probing
	if (isBinary(fileData))
		return false;

	QString text;
	if (const CTextEncodingDetector::DecodedText decodedText = CTextEncodingDetector::decodeUtfBom(fileData); !decodedText.encoding.isEmpty())
	{
		if (decodedText.encoding.compare(QStringLiteral("UTF-8"), Qt::CaseInsensitive) != 0)
			return false;

		text = decodedText.text;
	}
	else
	{
		auto utf8Text = decodeUtf8(fileData);
		if (!utf8Text)
			return false;

		text = std::move(*utf8Text);
	}

	showText(text);

	encodingChanged("UTF-8");
	setViewAsAction(_utf8Action);

	return true;
}

bool CTextViewer::asUtf16(const QByteArray& fileData)
{
	encodingChanged("UTF-16");

	const QString text = QStringDecoder{ utf16ByteOrder(fileData) }(fileData);
	showText(text);

	setViewAsAction(_utf16Action);

	return true;
}

bool CTextViewer::asHtml(const QByteArray& fileData)
{
	const auto result = CTextEncodingDetector::decodeWithLocaleFallback(fileData);
	if (result.text.isEmpty() && !fileData.isEmpty())
		return false;

	setMode(Mode::Rich);
	// Relative image paths resolve against the document URL
	_richView->document()->setMetaInformation(QTextDocument::DocumentUrl, QUrl::fromLocalFile(_sourceFilePath).toString());
	_richView->setHtml(result.text);
	setViewAsAction(_htmlAction);
	return true;
}

bool CTextViewer::asMarkdown(const QByteArray& fileData)
{
	const auto result = decodeUnicodeText(fileData);
	if (!result)
		return false;

	encodingChanged(result->encoding, result->language);
	setMode(Mode::Rich);
	_richView->document()->setMetaInformation(QTextDocument::DocumentUrl, QUrl::fromLocalFile(_sourceFilePath).toString());
	setMarkdownKeepingAllText(*_richView->document(), result->text);
	_richView->moveCursor(QTextCursor::Start);
	setViewAsAction(_markdownAction);
	return true;
}

void CTextViewer::viewCurrentFileAsHex()
{
	std::shared_ptr<const CByteSource> bytes = openIfTooLargeToLoad();
	const bool keepFileOpen = bytes != nullptr;
	if (QByteArray fileData; !keepFileOpen && readSource(fileData))
		bytes = std::make_shared<const CByteArraySource>(std::move(fileData));

	if (!bytes)
	{
		showLoadError(unreadableFileMessage(_sourceFilePath));
		updateViewAsCheck();
		return;
	}

	const int64_t position = positionInOpenFile();
	setMode(Mode::Lightning);
	_fastModeLabel->hide();
	_lightningViewer->setData(std::move(bytes));
	_keepsFileOpen = keepFileOpen;
	_contentStart = 0;
	if (keepFileOpen)
		scrollOpenFileTo(position);
	encodingChanged(tr("none - viewing raw data"));
	setViewAsAction(_hexAction);
	hideLoadError();
	_detectionSkippedLabel->hide();
}

std::shared_ptr<const CByteSource> CTextViewer::openIfTooLargeToLoad()
{
	// The size of the open file: on Windows, QFileInfo has the size of a symbolic link itself, and for a .lnk file that of its target
	std::shared_ptr<const CByteSource> file = CFileByteSource::open(_sourceFilePath);
	if (file && file->size() <= maxLoadedFileSize)
		file.reset();

	_htmlAction->setEnabled(!file);
	_markdownAction->setEnabled(!file);
	return file;
}

void CTextViewer::showTextFromDisk(std::shared_ptr<const CByteSource> file, const TextEncoding& encoding, QAction* viewAsAction)
{
	setMode(Mode::Lightning);
	_lightningViewer->setText(std::make_shared<const COffsetByteSource>(std::move(file), encoding.byteOrderMarkSize), encoding.decoder, maxLoadedFileSize);
	_keepsFileOpen = true;
	_contentStart = encoding.byteOrderMarkSize;
	encodingChanged(encoding.name, encoding.language);
	setViewAsAction(viewAsAction);
}

int64_t CTextViewer::positionInOpenFile() const
{
	if (!_keepsFileOpen)
		return 0;

	const int64_t topPosition = _contentStart + _lightningViewer->topPosition();
	return topPosition == _keptPosition.topPosition ? _keptPosition.position : topPosition;
}

void CTextViewer::scrollOpenFileTo(int64_t position)
{
	_lightningViewer->scrollToPosition(position - _contentStart);
	_keptPosition = { .position = position, .topPosition = _contentStart + _lightningViewer->topPosition() };
}

void CTextViewer::redecodeLargeFile(std::shared_ptr<const CByteSource> file, QAction* viewAsAction)
{
	const auto encodingToShow = [&]() -> TextEncoding {
		if (viewAsAction == _asciiAction)
			return latin1Encoding();
		if (viewAsAction == _utf8Action)
			return encodingOf(*QTextCodec::codecForName("UTF-8"), *file);
		if (viewAsAction == _utf16Action)
			return utf16EncodingFromSamples(*file);
		if (viewAsAction == nullptr)
		{
			if (std::optional<TextEncoding> detected = detectEncodingFromSamples(*file))
				return std::move(*detected);
		}
		return encodingOf(*QTextCodec::codecForLocale(), *file);
	};
	const TextEncoding encoding = encodingToShow();

	const int64_t position = positionInOpenFile();
	showTextFromDisk(std::move(file), encoding, viewAsAction ? viewAsAction : viewAsActionOf(encoding.name));
	scrollOpenFileTo(position);
	hideLoadError();
	_detectionSkippedLabel->hide(); // The user chose how to read the content
}

void CTextViewer::redecodeCurrentFile(bool (CTextViewer::*decoder)(const QByteArray&), QAction* viewAsAction)
{
	if (std::shared_ptr<const CByteSource> largeFile = openIfTooLargeToLoad())
	{
		redecodeLargeFile(std::move(largeFile), viewAsAction);
		return;
	}

	const std::optional<QByteArray> textData = readSourceOrShowError();
	if (!textData)
	{
		updateViewAsCheck();
		return;
	}

	// Null when the initial load failed: _sourceFilePath is set before the file is read, so an action can arrive with no viewer built
	QAbstractScrollArea* const scrollArea = liveView();
	const auto topPosition = _currentMode == Mode::Source && _sourceView ? _sourceView->topPosition() : CodeEditorWidget::TextPosition{};
	const int scrollPosition = scrollArea ? scrollArea->verticalScrollBar()->value() : 0;

	const Mode modeBefore = _currentMode;
	if (!(this->*decoder)(*textData))
	{
		updateViewAsCheck();
		return;
	}

	hideLoadError();
	_detectionSkippedLabel->hide(); // The user chose how to read the content
	// A decoder can switch to another view, which destroys scrollArea; and each viewer scrolls in units of its own
	if (scrollArea && _currentMode == modeBefore)
	{
		if (_currentMode == Mode::Source)
			_sourceView->scrollTo(topPosition);
		else
			scrollArea->verticalScrollBar()->setValue(scrollPosition);
	}
}

void CTextViewer::renderCurrentFile(bool (CTextViewer::*renderer)(const QByteArray&))
{
	if (openIfTooLargeToLoad()) // It has grown since it was shown
	{
		updateViewAsCheck();
		return;
	}

	const std::optional<QByteArray> textData = readSourceOrShowError();
	if (!textData || !(this->*renderer)(*textData))
		updateViewAsCheck();
	else
	{
		hideLoadError();
		_detectionSkippedLabel->hide();
	}
}

std::optional<QByteArray> CTextViewer::readSourceOrShowError()
{
	QByteArray textData;
	if (!readSource(textData))
	{
		showLoadError(unreadableFileMessage(_sourceFilePath));
		return {};
	}

	return std::optional{ std::move(textData) };
}

std::optional<CTextEncodingDetector::DecodedText> CTextViewer::decodeUnicodeText(const QByteArray& textData)
{
	if (const CTextEncodingDetector::DecodedText decodedText = CTextEncodingDetector::decodeUtfBom(textData); !decodedText.encoding.isEmpty())
		return decodedText;

	return CTextEncodingDetector::DecodedText{QString::fromUtf8(textData), "UTF-8", {}, 0.0};
}

bool CTextViewer::readSource(QByteArray& textData) const
{
	QFile file(_sourceFilePath);
	if (file.exists() && file.open(QIODevice::ReadOnly))
	{
		textData = file.readAll();
		return textData.size() > 0 || file.size() == 0;
	}
	else
		return false;
}

void CTextViewer::encodingChanged(const QString& encoding, const QString& language)
{
	QString message;
	if (!encoding.isEmpty())
		message = tr("Text encoding: ") % encoding;
	if (!language.isEmpty())
		message = message % ", " % tr("language: ") % language;

	_encodingLabel->setText(message);
}

void CTextViewer::setLineWrap(bool wrap)
{
	if (_richView)
		_richView->setWordWrapMode(wrap ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
	else if (_lightningViewer)
		_lightningViewer->setWordWrap(wrap);
}

QAbstractScrollArea* CTextViewer::liveView() const
{
	if (_sourceView)
		return _sourceView.get();
	if (_richView)
		return _richView.get();
	return _lightningViewer.get();
}

bool CTextViewer::eventFilter(QObject* watched, QEvent* event)
{
	if (event->type() != QEvent::ContextMenu)
		return CFileViewer::eventFilter(watched, event);

	// The event's local position is relative to the watched widget, the viewport or the view
	const QPoint globalPos = static_cast<QContextMenuEvent*>(event)->globalPos();
	QMenu* menu = nullptr;
	if (_sourceView)
		menu = _sourceView->createStandardContextMenu();
	else if (_richView)
	{
		// In document coordinates: a click on a link adds the link's items
		const QPoint viewportPos = _richView->viewport()->mapFromGlobal(globalPos);
		menu = _richView->createStandardContextMenu(viewportPos + QPoint{ _richView->horizontalScrollBar()->value(), _richView->verticalScrollBar()->value() });
	}
	else
		menu = _lightningViewer->createStandardContextMenu();

	assert_and_return_r(menu, true); // Null only for a text view that is not selectable

	// Owned by this widget, not the view, and shown without a nested event loop: a View menu command can replace the view while the menu is open
	menu->setParent(this, menu->windowFlags());
	CR() = connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
	appendViewerMenus(*menu);
	menu->popup(globalPos);
	event->accept();
	return true;
}

// A template because the source and rich views answer these calls without sharing a base that declares them
template <typename DocumentView>
static void initDocumentView(DocumentView& view)
{
	// Both the tab stop distance below and the wrap width depend on the font, so it goes on first
	view.setFont(CLightningFastViewerWidget::preferredFixedFont(view.font()));

	view.setReadOnly(true);
	view.setUndoRedoEnabled(false);
	// Unrounded: four rounded space widths drift off four spaces by up to 2 px
	view.setTabStopDistance(4 * QFontMetricsF{ view.font() }.horizontalAdvance(QLatin1Char{ ' ' }));
}

void CTextViewer::setMode(Mode mode)
{
	_currentMode = mode;

	// The window's focus widget, not hasFocus(): the window may be inactive, e.g. right after a file dialog
	const QWidget* const focusedWidget = window()->focusWidget();
	const bool viewerHadFocus = focusedWidget && (focusedWidget == this || focusedWidget == liveView());

	// Every content change passes through here
	_keepsFileOpen = false;
	// Must precede the view resets below: see setSearchInterface()
	_findBar->setSearchInterface(nullptr);

	if (mode != Mode::Source)
	{
		_sourceView.reset();
		updateContentTypeLabel(); // Names the highlighter's language while there is one, the MIME type otherwise
	}

	if (mode != Mode::Rich)
		_richView.reset();

	if (mode != Mode::Lightning)
		_lightningViewer.reset();

	switch (mode)
	{
	case Mode::Source:
		if (!_sourceView)
		{
			_sourceView = std::make_unique<CodeEditorWidget>(this);
			initDocumentView(*_sourceView);
			_viewOptions->attach(*_sourceView);
			_layout->insertWidget(0, _sourceView.get(), 1);
		}
		_findBar->setSearchInterface(std::make_unique<CTextEditSearchInterface<QPlainTextEdit>>(*_sourceView));
		break;

	case Mode::Rich:
		if (!_richView)
		{
			_richView = std::make_unique<QTextEdit>(this);
			initDocumentView(*_richView);
			_richView->setAcceptRichText(true);
			_layout->insertWidget(0, _richView.get(), 1);
		}
		_findBar->setSearchInterface(std::make_unique<CTextEditSearchInterface<QTextEdit>>(*_richView));
		break;

	case Mode::Lightning:
		if (!_lightningViewer)
		{
			_lightningViewer = std::make_unique<CLightningFastViewerWidget>(this);
			_layout->insertWidget(0, _lightningViewer.get(), 1);
		}
		_findBar->setSearchInterface(std::make_unique<CLightningFastViewerSearchInterface>(*_lightningViewer));
		break;
	}

	_fastModeLabel->setVisible(mode == Mode::Lightning); // viewCurrentFileAsHex() hides it: hex has no highlighted counterpart

	// Context menu requests go to eventFilter(): right-clicks arrive at the viewport, keyboard requests at the view, and the line number column passes its right-clicks up to the view.
	// The filter installed last runs first, so this one precedes the view's own filter on its viewport; reinstalling keeps it last.
	QAbstractScrollArea* const view = liveView();
	view->installEventFilter(this);
	view->viewport()->installEventFilter(this);

	setLineWrap(_viewOptions->lineWrapAction()->isChecked());

	setFocusProxy(view);
	if (viewerHadFocus)
	{
		view->show(); // The layout shows a new view only later, and a hidden widget cannot take the focus
		view->setFocus();
	}
}

void CTextViewer::showText(const QString& text)
{
	if (_fastViewerOnly || CodeEditorWidget::isSlowToShow(text))
	{
		setMode(Mode::Lightning);
		_lightningViewer->setText(text);
		return;
	}

	setMode(Mode::Source);
	_sourceView->setSourceText(text, _mimeType, _sourceFilePath);
	updateContentTypeLabel();
}

void CTextViewer::updateContentTypeLabel()
{
	QString format = _sourceView ? _sourceView->languageName() : QString{};
	if (format.isEmpty())
		format = _mimeType;

	_contentTypeLabel->setText(tr("Content format: ") + format);
}

QAction* CTextViewer::viewAsActionOf(const QString& encoding) const
{
	if (encoding.compare(QStringLiteral("UTF-8"), Qt::CaseInsensitive) == 0)
		return _utf8Action;
	if (encoding.startsWith(QStringLiteral("UTF-16"), Qt::CaseInsensitive))
		return _utf16Action;
	if (encoding.compare(QStringLiteral("ISO-8859-1"), Qt::CaseInsensitive) == 0)
		return _asciiAction; // It decodes as Latin-1
	if (encoding.compare(QLatin1String{ QTextCodec::codecForLocale()->name() }, Qt::CaseInsensitive) == 0)
		return _systemLocaleAction;
	return nullptr;
}

void CTextViewer::setViewAsAction(QAction* action)
{
	_viewAsAction = action;
	updateViewAsCheck();
}

void CTextViewer::updateViewAsCheck()
{
	if (_viewAsAction)
		_viewAsAction->setChecked(true);
	else if (QAction* const checkedAction = _viewAsGroup->checkedAction())
		checkedAction->setChecked(false);
}
