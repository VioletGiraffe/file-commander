#include "cfiletypebreakdown.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "qtcore_helpers/displayformatting.hpp"


DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QEvent>
#include <QLabel>
#include <QPainter>
#include <QStringList>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

#include <stdint.h>

static constexpr int BarHeight = 12;
static constexpr int BarLegendSpacing = 6;
static constexpr int SegmentGap = 2;

[[nodiscard]] static bool isDark(const QPalette& palette)
{
	return palette.color(QPalette::Window).lightness() < 128;
}

// Chosen for adjacent segments to stay distinct in FileCategory's order, for colour-blind users too
[[nodiscard]] static QColor categoryColor(const FileCategory category, const bool dark)
{
	switch (category)
	{
	case FileCategory::Image:    return dark ? QColor{ 0x33, 0x8c, 0xed } : QColor{ 0x25, 0x7d, 0xe0 };
	case FileCategory::Video:    return dark ? QColor{ 0xe7, 0x66, 0x24 } : QColor{ 0xf4, 0x72, 0x30 };
	case FileCategory::Audio:    return dark ? QColor{ 0x00, 0xa8, 0x88 } : QColor{ 0x00, 0xb8, 0x94 };
	case FileCategory::Document: return dark ? QColor{ 0xd2, 0x8e, 0x05 } : QColor{ 0xf2, 0xa6, 0x00 };
	case FileCategory::Text:     return dark ? QColor{ 0xe2, 0x4d, 0x8b } : QColor{ 0xee, 0x7f, 0xac };
	case FileCategory::Archive:  return dark ? QColor{ 0x0a, 0xac, 0x23 } : QColor{ 0x00, 0x8a, 0x17 };
	case FileCategory::Program:  return dark ? QColor{ 0x98, 0x87, 0xef } : QColor{ 0x6a, 0x4c, 0xe2 };
	case FileCategory::Other:    return { 0x8c, 0x8c, 0x8c };
	}
	assert_and_return_unconditional_r("Unknown file category", {});
}

[[nodiscard]] static QString categoryName(const FileCategory category)
{
	switch (category)
	{
	case FileCategory::Image:    return QObject::tr("Images");
	case FileCategory::Video:    return QObject::tr("Video");
	case FileCategory::Audio:    return QObject::tr("Audio");
	case FileCategory::Document: return QObject::tr("Documents");
	case FileCategory::Text:     return QObject::tr("Text and code");
	case FileCategory::Archive:  return QObject::tr("Archives");
	case FileCategory::Program:  return QObject::tr("Programs");
	case FileCategory::Other:    return QObject::tr("Other");
	}
	assert_and_return_unconditional_r("Unknown file category", {});
}

CFileTypeBreakdown::CFileTypeBreakdown(QWidget* parent) :
	QWidget(parent),
	_legend{ new QLabel(this) }
{
	_legend->setTextFormat(Qt::RichText);
	_legend->setWordWrap(true);

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, BarHeight + BarLegendSpacing, 0, 0);
	layout->addWidget(_legend);
}

void CFileTypeBreakdown::setCategories(const Categories& categories)
{
	_categories = categories;
	updateLegend();
	update();
}

void CFileTypeBreakdown::changeEvent(QEvent* event)
{
	QWidget::changeEvent(event);
	if (event->type() == QEvent::PaletteChange)
		updateLegend();
}

void CFileTypeBreakdown::paintEvent(QPaintEvent* /*event*/)
{
	uint64_t totalSize = 0;
	for (const FolderSummary::CategoryTotals& totals : _categories)
		totalSize += totals.size;

	QPainter painter(this);
	if (totalSize == 0)
	{
		painter.fillRect(0, 0, width(), BarHeight, palette().alternateBase());
		return;
	}

	const bool dark = isDark(palette());
	uint64_t sizeBefore = 0;
	for (size_t i = 0; i < FileCategoryCount; ++i)
	{
		const auto xAt = [&](const uint64_t size) { return static_cast<int>(static_cast<double>(size) / static_cast<double>(totalSize) * width()); };
		const int left = xAt(sizeBefore);
		sizeBefore += _categories[i].size;
		const int right = xAt(sizeBefore);
		// A segment not wider than the gap is left to the legend
		const int segmentWidth = right - left - (sizeBefore < totalSize ? SegmentGap : 0);
		if (segmentWidth > 0)
			painter.fillRect(left, 0, segmentWidth, BarHeight, categoryColor(static_cast<FileCategory>(i), dark));
	}
}

void CFileTypeBreakdown::updateLegend()
{
	const bool dark = isDark(palette());
	QStringList entries;
	for (size_t i = 0; i < FileCategoryCount; ++i)
	{
		const FolderSummary::CategoryTotals& totals = _categories[i];
		if (totals.files == 0)
			continue;

		const auto category = static_cast<FileCategory>(i);
		QString text = tr("%1: %2 (%3)").arg(categoryName(category)).arg(totals.files).arg(fileSizeToString(totals.size));
		text.replace(' ', QChar::Nbsp); // The legend wraps between the entries only
		entries.push_back(QStringLiteral("<span style=\"color:%1\">■</span>&nbsp;%2").arg(categoryColor(category, dark).name(), text));
	}
	_legend->setText(entries.join(QStringLiteral("&nbsp;&nbsp; ")));
}
