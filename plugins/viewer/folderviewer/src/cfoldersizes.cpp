#include "cfoldersizes.h"


// Submodule includes
#include "qtcore_helpers/displayformatting.hpp"


DISABLE_COMPILER_WARNINGS
#include <QDir>
#include <QHelpEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QToolTip>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <numeric>
#include <utility>

// Quick view shows a folder per cursor move: only a folder the cursor rests on is scanned
static constexpr std::chrono::milliseconds ScanDelay{ 400 };
static constexpr std::chrono::milliseconds ProgressInterval{ 200 };

static constexpr int RowPadding = 3;
static constexpr int RowSpacing = 2;
static constexpr int TextMargin = 6;
static constexpr int ButtonSpacing = 6;

CFolderSizes::CFolderSizes(CThreadPool& scanPool, QWidget* parent) :
	QWidget(parent),
	_scanPool{ scanPool },
	_scanButton{ new QPushButton(tr("Calculate folder sizes"), this) }
{
	setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

	_scanButton->setFocusPolicy(Qt::TabFocus); // In quick view, a click leaves the focus in the file list
	_scanButton->hide();
	connect(_scanButton, &QPushButton::clicked, this, &CFolderSizes::startScan);

	_startTimer.setSingleShot(true);
	_startTimer.setInterval(ScanDelay);
	connect(&_startTimer, &QTimer::timeout, this, &CFolderSizes::startScan);

	_progressTimer.setInterval(ProgressInterval);
	connect(&_progressTimer, &QTimer::timeout, this, &CFolderSizes::showScanProgress);
}

void CFolderSizes::setSource(FolderSizesSource source, const bool scanUnasked)
{
	cancelScan();
	_source = std::move(source);
	_scanUnasked = scanUnasked;
	discardSizes();
	if (_active)
		scanWhenDue();
}

void CFolderSizes::setActive(const bool active)
{
	_active = active;
	if (active)
	{
		scanWhenDue();
		return;
	}

	cancelScan();
	if (_state == State::Scanning)
		discardSizes();
}

void CFolderSizes::stopAndWait()
{
	if (_scan)
		_scan->cancelAndWait();
	cancelScan();
	_scanUnasked = false;
	if (_state != State::Complete)
		discardSizes();
}

void CFolderSizes::scanWhenDue()
{
	if (_state == State::NotScanned && _scanUnasked)
		_startTimer.start();
}

void CFolderSizes::startScan()
{
	std::vector<QString> folders;
	folders.reserve(_source.subfolders.size());
	for (const QString& name : _source.subfolders)
		folders.push_back(_source.folder + name);

	_scan = std::make_unique<CFolderSizeScan>(std::move(folders), _scanPool);
	_progressTimer.start();
	setState(State::Scanning);
}

void CFolderSizes::cancelScan()
{
	_startTimer.stop();
	_progressTimer.stop();
	_scan.reset();
}

void CFolderSizes::showScanProgress()
{
	const bool finished = _scan->finished(); // Before the sizes, which are final only then
	_subfolderSizes = _scan->sizesSoFar();
	if (!finished)
	{
		updateItems();
		return;
	}

	const bool complete = _scan->complete();
	cancelScan();
	if (complete)
		setState(State::Complete);
	else // It failed: partial sizes must not pass for final ones
	{
		_scanUnasked = false;
		discardSizes();
	}
}

void CFolderSizes::discardSizes()
{
	_subfolderSizes.assign(_source.subfolders.size(), 0);
	setState(_source.subfolders.empty() ? State::Complete : State::NotScanned);
}

void CFolderSizes::setState(const State state)
{
	_state = state;
	_scanButton->setVisible(_state == State::NotScanned && !_scanUnasked);
	_scanButton->adjustSize();
	updateItems();
	updateGeometry();
}

void CFolderSizes::updateItems()
{
	_items = largestItems(_source, _subfolderSizes, MaxSizedItems);
	update();
	emit titleChanged(title());
}

QString CFolderSizes::title() const
{
	const QString total = fileSizeToString(std::accumulate(_subfolderSizes.begin(), _subfolderSizes.end(), _source.filesSize));
	switch (_state)
	{
	case State::Complete: return tr("Sizes (%1)").arg(total);
	case State::Scanning: return tr("Sizes (%1 so far)").arg(total);
	case State::NotScanned: break;
	}
	return tr("Sizes");
}

int CFolderSizes::rowHeight() const
{
	return fontMetrics().height() + 2 * RowPadding;
}

QRect CFolderSizes::rowRect(const size_t index) const
{
	const int top = _scanButton->isHidden() ? 0 : _scanButton->height() + ButtonSpacing;
	return { 0, top + static_cast<int>(index) * (rowHeight() + RowSpacing), width(), rowHeight() };
}

uint64_t CFolderSizes::itemsNotListed() const
{
	return _source.files + _source.subfolders.size() - _items.size();
}

QSize CFolderSizes::sizeHint() const
{
	const size_t rows = _items.size() + (itemsNotListed() > 0 ? 1 : 0);
	return { fontMetrics().averageCharWidth() * 60, rowRect(rows).top() };
}

QSize CFolderSizes::minimumSizeHint() const
{
	return { fontMetrics().averageCharWidth() * 20, sizeHint().height() };
}

bool CFolderSizes::event(QEvent* event)
{
	if (event->type() != QEvent::ToolTip)
		return QWidget::event(event);

	const auto* helpEvent = static_cast<QHelpEvent*>(event);
	for (size_t i = 0; i < _items.size(); ++i)
	{
		if (const QRect rect = rowRect(i); rect.contains(helpEvent->pos()))
		{
			QToolTip::showText(helpEvent->globalPos(), QString{ "<qt>" + _items[i].name.toHtmlEscaped() + "</qt>" }, this, rect);
			return true;
		}
	}
	QToolTip::hideText();
	return true;
}

void CFolderSizes::paintEvent(QPaintEvent* event)
{
	QPainter painter(this);
	QColor barColor = palette().color(QPalette::Highlight);
	barColor.setAlphaF(0.3f); // The text is painted over it

	const uint64_t largestSize = _items.empty() ? 0 : _items.front().size;
	for (size_t i = 0; i < _items.size(); ++i)
	{
		const QRect row = rowRect(i);
		if (!row.intersects(event->rect()))
			continue;

		const SizedItem& item = _items[i];
		painter.fillRect(row, palette().alternateBase());
		if (largestSize > 0)
		{
			const double share = static_cast<double>(item.size) / static_cast<double>(largestSize);
			painter.fillRect(QRect{ row.left(), row.top(), static_cast<int>(share * row.width()), row.height() }, barColor);
		}

		const bool sizeKnown = !item.isFolder || item.size > 0 || _state == State::Complete;
		const QString sizeText = sizeKnown ? fileSizeToString(item.size) : QStringLiteral("...");
		const QRect textRect = row.adjusted(TextMargin, 0, -TextMargin, 0);
		const int nameWidth = textRect.width() - fontMetrics().horizontalAdvance(sizeText) - 2 * TextMargin;
		const QString name = item.isFolder ? QString{ item.name + QDir::separator() } : item.name;
		painter.setPen(palette().color(QPalette::Text));
		painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, fontMetrics().elidedText(name, Qt::ElideMiddle, nameWidth));
		painter.drawText(textRect, Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine, sizeText);
	}

	if (const uint64_t notListed = itemsNotListed(); notListed > 0)
	{
		painter.setPen(palette().color(QPalette::PlaceholderText));
		painter.drawText(rowRect(_items.size()).adjusted(TextMargin, 0, -TextMargin, 0), Qt::AlignLeft | Qt::AlignVCenter, tr("and %1 more").arg(notListed));
	}
}
