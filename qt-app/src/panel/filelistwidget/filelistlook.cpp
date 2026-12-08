#include "filelistlook.h"

// Submodule includes
#include "theme/colorutils.h"


DISABLE_COMPILER_WARNINGS
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QRectF>
RESTORE_COMPILER_WARNINGS

FileListItemHighlight itemHighlight(const FileListLook& look, const QPalette& palette, const bool selected, const bool cursor, const bool activePanel)
{
	FileListItemHighlight highlight;
	if (!selected && !cursor)
		return highlight;

	// The colours of an active window, by design: the panels look the same while a dialog is open
	const auto color = [&palette](const QPalette::ColorRole role) { return palette.color(QPalette::Active, role); };
	const QColor cursorColor = activeCursorColor(look, palette);
	const bool barCursor = cursor && activePanel && look.cursor == FileListLook::Cursor::Bar;
	const QColor inactiveCursor = look.inactiveCursorColor.isValid() ? look.inactiveCursorColor : ColorUtils::mix(color(QPalette::Base), color(QPalette::Text), 0.3f);
	const bool inactiveCursorFill = cursor && !selected && !activePanel && look.inactiveCursor == FileListLook::InactiveCursor::Fill;

	if (selected || activePanel || inactiveCursorFill)
	{
		highlight.fill = barCursor ? cursorColor : selected ? color(QPalette::Highlight)
			: activePanel ? ColorUtils::mix(color(QPalette::Base), cursorColor, 0.15f) : inactiveCursor;
	}

	if (cursor && !barCursor && !inactiveCursorFill)
	{
		highlight.outline = activePanel ? cursorColor : inactiveCursor;
		highlight.outlineWidth = activePanel ? 1.5 : 1.0;
	}

	if (barCursor)
		highlight.text = ColorUtils::readableTextOn(cursorColor, color(QPalette::Base));

	return highlight;
}

QColor activeCursorColor(const FileListLook& look, const QPalette& palette)
{
	// The colours of an active window, by design: the panels look the same while a dialog is open
	return look.cursorColor.isValid() ? look.cursorColor : palette.color(QPalette::Active, QPalette::Accent);
}

void paintItemHighlight(QPainter& painter, const FileListItemHighlight& highlight, const QRectF& area, const qreal radius)
{
	if (!highlight.fill.isValid() && !highlight.outline.isValid())
		return;

	painter.save();
	painter.setRenderHint(QPainter::Antialiasing);

	if (highlight.fill.isValid())
	{
		painter.setPen(Qt::NoPen);
		painter.setBrush(highlight.fill);
		painter.drawRoundedRect(area, radius, radius);
	}

	if (highlight.outline.isValid())
	{
		const qreal width = highlight.outlineWidth;
		painter.setPen(QPen{ highlight.outline, width });
		painter.setBrush(Qt::NoBrush);
		// Inset by half the pen: the stroke stays inside the fill rect
		painter.drawRoundedRect(area.adjusted(width / 2, width / 2, -width / 2, -width / 2), radius, radius);
	}

	painter.restore();
}
