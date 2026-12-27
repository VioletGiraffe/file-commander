#include "creadmeview.h"

#include "plugininterface/cpluginproxy.h"


// Submodule includes
#include "text/markdownimport.h"
#include "utils/desktopservices.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractTextDocumentLayout>
#include <QKeyEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextOption>
#include <QTextTable>
#include <QUrl>
#include <QWheelEvent>
#include <QtMath>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <utility>
#include <vector>

static constexpr qsizetype MaxReadmeBytes = 64 * 1024;
// The whole text is laid out on the UI thread, which is slow for large tables: only this much until the user asks for all of it
static constexpr int MaxLengthAtFirst = 8 * 1024;
// Quick view shows a folder per cursor move: only a folder the cursor rests on gets its README read
static constexpr std::chrono::milliseconds StartDelay{ 150 };
static constexpr int LinesAtFirst = 25;
static constexpr int ButtonSpacing = 6;

namespace {

// Loads no style sheets or backgrounds; removeImages() is for the images. Qt would open the README's URLs on the UI thread,
// and a file URL can name a server that whoever wrote the README chose.
class CReadmeDocument final : public QTextDocument
{
public:
	using QTextDocument::QTextDocument;

protected:
	// Not null: Qt then opens the URL itself
	QVariant loadResource(int /*type*/, const QUrl& /*name*/) override
	{
		return QStringLiteral(" ");
	}
};

class CReadmeBrowser final : public QTextBrowser
{
public:
	using QTextBrowser::QTextBrowser;

protected:
	// The page scrolls instead
	void wheelEvent(QWheelEvent* event) override
	{
		event->ignore();
	}

	void keyPressEvent(QKeyEvent* event) override
	{
		switch (event->key())
		{
		case Qt::Key_Up:
		case Qt::Key_Down:
		case Qt::Key_PageUp:
		case Qt::Key_PageDown:
			event->ignore();
			break;
		default:
			QTextBrowser::keyPressEvent(event);
		}
	}
};

void openWebLink(const QUrl& url)
{
	// No local files: opening one can start a program
	const QString scheme = url.scheme();
	if (scheme == QLatin1StringView{ "https" } || scheme == QLatin1StringView{ "http" } || scheme == QLatin1StringView{ "mailto" })
		openUrl(url);
}

// Must be called before the document is laid out: Qt then opens the images' files, above 100% display scaling without calling loadResource()
void removeImages(QTextDocument& document)
{
	std::vector<std::pair<int, int>> images; // Position and length
	for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
	{
		for (auto it = block.begin(); !it.atEnd(); ++it)
		{
			if (const QTextFragment fragment = it.fragment(); fragment.charFormat().isImageFormat())
				images.emplace_back(fragment.position(), fragment.length());
		}
	}

	QTextCursor cursor{ &document };
	cursor.beginEditBlock(); // Otherwise a paragraph of many images is processed again after each removal
	for (auto image = images.rbegin(); image != images.rend(); ++image) // From the end: a removal moves what follows it
	{
		cursor.setPosition(image->first);
		cursor.setPosition(image->first + image->second, QTextCursor::KeepAnchor);
		cursor.removeSelectedText();
	}
	cursor.endEditBlock();
}

// Leaves whole blocks and table rows of about maxLength characters in total. False if there is nothing to remove.
bool removeTextAfter(QTextDocument& document, const int maxLength)
{
	const QTextBlock firstRemoved = document.findBlock(maxLength).next();
	if (!firstRemoved.isValid())
		return false;

	const int lengthBefore = document.characterCount();
	QTextCursor cursor{ firstRemoved };
	QTextTable* outermostTable = nullptr;
	for (QTextFrame* frame = cursor.currentFrame(); frame; frame = frame->parentFrame())
	{
		if (auto* const table = qobject_cast<QTextTable*>(frame))
			outermostTable = table;
	}

	int removeFrom = firstRemoved.position();
	if (outermostTable)
	{
		const int nextRow = outermostTable->cellAt(cursor).row() + 1;
		if (nextRow < outermostTable->rows())
			outermostTable->removeRows(nextRow, outermostTable->rows() - nextRow);
		removeFrom = outermostTable->lastPosition() + 1;
	}
	cursor.setPosition(removeFrom);
	cursor.setPosition(document.characterCount() - 1, QTextCursor::KeepAnchor);
	cursor.removeSelectedText();
	return document.characterCount() < lengthBefore;
}

// Code blocks are set not to wrap, and the page does not scroll sideways
void makeAllLinesWrap(QTextDocument& document)
{
	QTextCursor cursor{ &document };
	cursor.beginEditBlock();
	for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
	{
		QTextBlockFormat format = block.blockFormat();
		if (!format.nonBreakableLines())
			continue;

		format.setNonBreakableLines(false);
		cursor.setPosition(block.position());
		cursor.setBlockFormat(format);
	}
	cursor.endEditBlock();
}

}

CReadmeView::CReadmeView(CPluginProxy& proxy, QWidget* parent) :
	QWidget(parent),
	_proxy{ proxy },
	_textArea{ new QWidget(this) },
	_browser{ new CReadmeBrowser(_textArea) },
	_showAllButton{ new QPushButton(tr("Show all"), this) }
{
	_browser->setFrameShape(QFrame::NoFrame);
	_browser->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	_browser->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	_browser->setFocusPolicy(Qt::ClickFocus);
	_browser->setOpenLinks(false);
	connect(_browser, &QTextBrowser::anchorClicked, this, &openWebLink);
	connect(_browser, &QTextBrowser::highlighted, _browser, [this](const QUrl& url) { _browser->setToolTip(url.toString(QUrl::FullyEncoded)); });

	_showAllButton->setFocusPolicy(Qt::TabFocus); // In quick view, a click leaves the focus in the file list
	connect(_showAllButton, &QPushButton::clicked, this, [this] {
		_showAll = true;
		showReadme();
	});

	_startTimer.setSingleShot(true);
	_startTimer.setInterval(StartDelay);
	connect(&_startTimer, &QTimer::timeout, this, &CReadmeView::startReading);

	updateLayout();
}

CReadmeView::~CReadmeView()
{
	cancelReading();
}

void CReadmeView::setFile(std::optional<ReadmeFile> file)
{
	if (file && file == _file && (_readme || _startTimer.isActive() || _cancelled))
		return;

	cancelReading();
	_file = std::move(file);
	_readme.reset();
	_showAll = false;
	showMessage({});
	if (_active && _file)
		_startTimer.start();
}

void CReadmeView::setActive(const bool active)
{
	_active = active;
	if (!active)
		cancelReading();
	else if (_file && !_readme)
		startReading();
}

void CReadmeView::stop()
{
	cancelReading();
	if (_file && !_readme)
		showMessage(tr("The folder was closed"));
}

void CReadmeView::startReading()
{
	_cancelled = std::make_shared<std::atomic_bool>(false);
	_proxy.enqueue([this, proxy = &_proxy, path = _file->file.path, cancelled = _cancelled] {
		if (*cancelled)
			return;

		proxy->execOnUiThread([this, cancelled, readme = readReadme(path, MaxReadmeBytes)] {
			// Not cancelled: the view is alive and still waits for this file
			if (*cancelled)
				return;

			_cancelled.reset();
			_readme = readme;
			if (_readme)
				showReadme();
			else
				showMessage(tr("Cannot read the file"));
		});
	});
}

void CReadmeView::cancelReading()
{
	_startTimer.stop();
	if (_cancelled)
		*_cancelled = true;
	_cancelled.reset();
}

void CReadmeView::showReadme()
{
	// Complete before the browser gets it and lays it out
	auto* const document = new CReadmeDocument(_browser);
	document->setDefaultFont(_browser->font());
	if (_file->isMarkdown)
	{
		setMarkdownKeepingAllText(*document, _readme->text);
		removeImages(*document);
		makeAllLinesWrap(*document);
	}
	else
		document->setPlainText(_readme->text);

	_partOfTextLaidOut = !_showAll && removeTextAfter(*document, MaxLengthAtFirst);
	if (_readme->truncated && !_partOfTextLaidOut)
	{
		QTextCursor cursor{ document };
		cursor.movePosition(QTextCursor::End);
		QTextCharFormat italic;
		italic.setFontItalic(true);
		cursor.insertBlock(QTextBlockFormat{}, italic);
		cursor.insertText(tr("The rest of the file is not shown here."));
	}

	const QPointer<QTextDocument> previousDocument = _browser->document();
	_browser->setDocument(document);
	delete previousDocument; // Unless setDocument() did
	connect(document->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this, &CReadmeView::updateLayout);
	updateLayout();
}

void CReadmeView::showMessage(const QString& text)
{
	_partOfTextLaidOut = false;
	_browser->document()->setPlainText(text);
	updateLayout();
}

void CReadmeView::resizeEvent(QResizeEvent* event)
{
	QWidget::resizeEvent(event);
	updateLayout();
}

void CReadmeView::updateLayout()
{
	// First: a new width lays the text out again, and that calls this function from within
	_browser->resize(width(), _browser->height());

	const QScrollBar* const horizontalBar = _browser->horizontalScrollBar(); // For a wide table
	const int browserHeight = qCeil(_browser->document()->documentLayout()->documentSize().height())
		+ (horizontalBar->maximum() > 0 ? horizontalBar->sizeHint().height() : 0);
	const int heightAtFirst = LinesAtFirst * fontMetrics().lineSpacing();
	const int shownHeight = _showAll ? browserHeight : qMin(browserHeight, heightAtFirst);
	const bool allShown = shownHeight == browserHeight && !_partOfTextLaidOut;

	_textArea->setGeometry(0, 0, width(), shownHeight);
	_browser->resize(width(), browserHeight);
	_showAllButton->setVisible(!allShown);
	_showAllButton->adjustSize();
	_showAllButton->move(0, shownHeight + ButtonSpacing);
	setFixedHeight(allShown ? shownHeight : shownHeight + ButtonSpacing + _showAllButton->height());
}
