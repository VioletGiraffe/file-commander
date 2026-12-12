#pragma once

// Private to cimageviewer.cpp: nothing else includes this header, so everything in it has internal linkage.

#include "CaptureMetadata.h"
#include "compiler/compiler_warnings_control.h"
#include "EmbeddedMetadata.h"
#include "Exif.h"
#include "Jpeg.h"
#include "MetadataRows.h"
#include "utils/scoped_cursor.h"

DISABLE_COMPILER_WARNINGS
#include <QAction>
#include <QByteArrayView>
#include <QClipboard>
#include <QColorSpace>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHeaderView>
#include <QImage>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QScrollArea>
#include <QStringList>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWidget>
#include <QtMath>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace {

// Frames that share a delay, as one entry. Frame numbers are 1-based and inclusive.
struct DelayRun
{
	int firstFrame;
	int lastFrame;
	int delayMs;
};

struct ImageFileInfo
{
	QByteArray format; // QImageReader's
	qint64 fileSize = 0;
	std::vector<int> frameDelaysMs; // empty unless the file holds more than one frame
	int loopCount = 0;              // QImageReader's
	std::optional<ImageMetadata::JpegTraits> jpegTraits; // empty unless the file starts with SOI and its headers parse
	ImageMetadata::ExifTags exif;           // every entry, those capture holds included
	ImageMetadata::CaptureMetadata capture; // decoded from exif
	QByteArray iccProfile;                  // the embedded one; empty without one
	bool exifAdobeRgb = false;              // a JPEG's EXIF declares Adobe RGB
};

[[nodiscard]] ImageFileInfo readImageFileInfo(const QString& imagePath)
{
	QFile file{ imagePath };
	if (!file.open(QIODevice::ReadOnly))
		return { .fileSize = QFileInfo{ imagePath }.size() };

	ImageFileInfo info{ .fileSize = file.size() };

	// Mapped: only the headers are read, however large the file
	if (const uchar* data = file.map(0, info.fileSize))
	{
		const QByteArrayView bytes{ data, info.fileSize };
		ImageMetadata::EmbeddedMetadata embedded = ImageMetadata::readEmbeddedMetadata(bytes);
		ImageMetadata::ExifTags undecodedExif = embedded.exif;
		info.capture = ImageMetadata::takeCaptureMetadata(undecodedExif);
		info.exif = std::move(embedded.exif);
		info.iccProfile = std::move(embedded.iccProfile);

		if (bytes.startsWith("\xFF\xD8")) // SOI
		{
			info.jpegTraits = ImageMetadata::readJpegTraits(bytes);
			info.exifAdobeRgb = ImageMetadata::readJpegExif(bytes).adobeRgb;
		}
	}

	// format() and loopCount() go before the frame loop, which consumes the reader
	QImageReader reader{ &file };
	info.format = reader.format();
	if (!reader.supportsAnimation()) // True for every GIF, single-frame ones included
		return info;
	info.loopCount = reader.loopCount();

	// Qt exposes a frame's delay only at that frame, and the GIF handler cannot seek, so every frame must be decoded to read them all.
	const ScopedWaitCursor waitCursor;
	std::vector<int> delaysMs;
	while (!reader.read().isNull())
		delaysMs.push_back(reader.nextImageDelay());

	if (delaysMs.size() > 1)
		info.frameDelaysMs = std::move(delaysMs);
	return info;
}

[[nodiscard]] std::vector<DelayRun> collapseDelayRuns(const std::vector<int>& delaysMs)
{
	std::vector<DelayRun> runs;
	for (size_t i = 0; i < delaysMs.size(); ++i)
	{
		const int frameNumber = static_cast<int>(i) + 1;
		if (!runs.empty() && runs.back().delayMs == delaysMs[i])
			runs.back().lastFrame = frameNumber;
		else
			runs.push_back({ frameNumber, frameNumber, delaysMs[i] });
	}

	return runs;
}

// The whole width is the animation's duration, marked wherever the frame delay changes.
// Not marked per frame: at a few hundred frames the marks merge into a solid block.
class CFrameDelayBar final : public QWidget
{
public:
	// Requires a non-empty delaysMs, so the total is never zero.
	CFrameDelayBar(std::vector<int> delaysMs, QWidget* parent);

	[[nodiscard]] QSize sizeHint() const override;

protected:
	void paintEvent(QPaintEvent* e) override;

private:
	const std::vector<int> _delaysMs;
	const int _totalMs;
};

inline CFrameDelayBar::CFrameDelayBar(std::vector<int> delaysMs, QWidget* parent) :
	QWidget(parent),
	_delaysMs{ std::move(delaysMs) },
	_totalMs{ std::accumulate(_delaysMs.begin(), _delaysMs.end(), 0) }
{
	setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
}

inline QSize CFrameDelayBar::sizeHint() const
{
	return QSize{ 240, fontMetrics().height() };
}

inline void CFrameDelayBar::paintEvent(QPaintEvent*)
{
	QPainter painter{ this };
	const QRect bar = rect();

	painter.fillRect(bar, palette().color(QPalette::Highlight));

	painter.setPen(palette().color(QPalette::Base));
	int elapsedMs = 0;
	for (size_t i = 0; i + 1 < _delaysMs.size(); ++i) // The last frame ends at the right edge, which needs no mark
	{
		elapsedMs += _delaysMs[i];
		if (_delaysMs[i + 1] == _delaysMs[i])
			continue;

		const int x = bar.x() + qRound((qreal)bar.width() * elapsedMs / _totalMs);
		painter.drawLine(x, bar.top(), x, bar.bottom());
	}

	painter.setPen(palette().color(QPalette::Mid));
	painter.drawRect(bar.adjusted(0, 0, -1, -1));
}

class CImageInfoDialog final : public QDialog
{
public:
	// image is the frame on screen, with the color space Qt read from the file; imagePath is re-read for the facts only the file carries.
	CImageInfoDialog(const QString& imagePath, const QImage& image, QWidget* parent);

private:
	QLabel* addRow(QFormLayout* form, const QString& label, const QString& value); // Returns the value label
	[[nodiscard]] QGroupBox* createJpegGroup(const ImageMetadata::JpegTraits& traits);
	[[nodiscard]] QWidget* createGroupsPage(const std::vector<ImageMetadata::MetadataGroup>& groups);
	[[nodiscard]] QTreeWidget* createExifTree(const ImageMetadata::ExifTags& tags);
};

inline QLabel* CImageInfoDialog::addRow(QFormLayout* form, const QString& label, const QString& value)
{
	QLabel* valueLabel = new QLabel(value, this);
	valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	form->addRow(label, valueLabel);
	return valueLabel;
}

inline QGroupBox* CImageInfoDialog::createJpegGroup(const ImageMetadata::JpegTraits& traits)
{
	using ImageMetadata::JpegChromaSubsampling;
	using ImageMetadata::JpegHuffmanTables;

	QGroupBox* group = new QGroupBox(tr("JPEG"), this);
	QFormLayout* form = new QFormLayout(group);

	QString encoding = traits.lossless ? tr("Lossless") : traits.progressive ? tr("Progressive") : traits.baseline ? tr("Baseline") : tr("Extended sequential");
	if (traits.arithmetic)
		encoding += tr(", arithmetic coding");
	if (traits.precision != 8)
		encoding += tr(", %1-bit").arg(traits.precision);
	addRow(form, tr("Encoding"), encoding);

	QString huffmanTables;
	switch (traits.huffmanTables)
	{
	case JpegHuffmanTables::NotProbed: break;
	case JpegHuffmanTables::None: huffmanTables = tr("none (the standard ones implied)"); break;
	case JpegHuffmanTables::Standard: huffmanTables = tr("standard (not optimized)"); break;
	case JpegHuffmanTables::Optimized: huffmanTables = tr("optimized"); break;
	case JpegHuffmanTables::Custom: huffmanTables = tr("custom (the encoder's fixed tables)"); break;
	}
	if (!huffmanTables.isEmpty())
		addRow(form, tr("Huffman tables"), huffmanTables);

	QString subsampling;
	switch (traits.chromaSubsampling())
	{
	case JpegChromaSubsampling::Gray: subsampling = tr("none (grayscale)"); break;
	case JpegChromaSubsampling::Chroma444: subsampling = QStringLiteral("4:4:4"); break;
	case JpegChromaSubsampling::Chroma422: subsampling = QStringLiteral("4:2:2"); break;
	case JpegChromaSubsampling::Chroma420: subsampling = QStringLiteral("4:2:0"); break;
	case JpegChromaSubsampling::Chroma440: subsampling = QStringLiteral("4:4:0"); break;
	case JpegChromaSubsampling::Chroma411: subsampling = QStringLiteral("4:1:1"); break;
	case JpegChromaSubsampling::Chroma441: subsampling = QStringLiteral("4:4:1"); break;
	case JpegChromaSubsampling::Other:
	{
		QStringList factors;
		for (const ImageMetadata::JpegComponent& component : traits.components)
			factors += QStringLiteral("%1x%2").arg(int{ component.horizontalSampling }).arg(int{ component.verticalSampling });
		subsampling = factors.join(QStringLiteral(", "));
		break;
	}
	}
	addRow(form, tr("Chroma subsampling"), subsampling);

	const int interval = traits.restartInterval;
	addRow(form, tr("Restart markers"), interval == 0 ? tr("no") : (interval == 1 ? tr("every MCU") : tr("every %1 MCUs").arg(interval)));

	return group;
}

inline QWidget* CImageInfoDialog::createGroupsPage(const std::vector<ImageMetadata::MetadataGroup>& groups)
{
	QWidget* page = new QWidget(this);
	QVBoxLayout* layout = new QVBoxLayout(page);
	layout->setContentsMargins({}); // as the general page's
	for (const ImageMetadata::MetadataGroup& group : groups)
	{
		QGroupBox* box = new QGroupBox(group.title, page);
		QFormLayout* form = new QFormLayout(box);
		for (const ImageMetadata::MetadataRow& row : group.rows)
			addRow(form, row.key, row.value)->setWordWrap(true); // Free text, such as a description, can be any length
		layout->addWidget(box);
	}
	layout->addStretch();
	return page;
}

inline QTreeWidget* CImageInfoDialog::createExifTree(const ImageMetadata::ExifTags& tags)
{
	QTreeWidget* tree = new QTreeWidget(this);
	tree->setHeaderLabels({ tr("Tag"), tr("Value") });
	tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
	tree->setUniformRowHeights(true);
	for (const ImageMetadata::MetadataGroup& group : ImageMetadata::exifGroups(tags))
	{
		QTreeWidgetItem* directory = new QTreeWidgetItem(tree, { group.title });
		directory->setFirstColumnSpanned(true);
		for (const ImageMetadata::MetadataRow& row : group.rows)
			(new QTreeWidgetItem(directory, { row.key, row.value }))->setToolTip(0, row.keyToolTip);
	}
	tree->expandAll();
	tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);

	// The selected rows as "tag: value" lines, in tree order
	QAction* copyAction = new QAction(tr("Copy"), tree);
	copyAction->setShortcut(QKeySequence::Copy);
	copyAction->setShortcutContext(Qt::WidgetShortcut);
	tree->addAction(copyAction);
	tree->setContextMenuPolicy(Qt::ActionsContextMenu);
	connect(copyAction, &QAction::triggered, tree, [tree] {
		QStringList lines;
		for (QTreeWidgetItemIterator it{ tree, QTreeWidgetItemIterator::Selected }; *it; ++it)
		{
			const QTreeWidgetItem* item = *it;
			lines += item->parent() ? item->text(0) + QStringLiteral(": ") + item->text(1) : item->text(0);
		}
		if (!lines.empty())
			QGuiApplication::clipboard()->setText(lines.join(u'\n'));
	});
	return tree;
}

inline CImageInfoDialog::CImageInfoDialog(const QString& imagePath, const QImage& image, QWidget* parent) :
	QDialog(parent)
{
	setWindowTitle(tr("Image info"));

	const ImageFileInfo info = readImageFileInfo(imagePath);
	const std::vector<int>& delaysMs = info.frameDelaysMs;
	const int frameCount = delaysMs.empty() ? 1 : static_cast<int>(delaysMs.size());

	QFormLayout* fileForm = new QFormLayout;

	addRow(fileForm, tr("Format"), QString::fromLatin1(info.format).toUpper());
	addRow(fileForm, tr("File size"), QLocale{}.formattedDataSize(info.fileSize));
	addRow(fileForm, tr("Dimensions"), tr("%1 x %2 (%3 MP)").arg(image.width()).arg(image.height()).
		arg(image.width() * image.height() * 1e-6, 0, 'f', 1));
	if (info.capture.orientation)
		addRow(fileForm, tr("Orientation"), ImageMetadata::exifCodeText(*info.capture.orientation, ImageMetadata::orientationName));
	const int channelCount = image.isGrayscale() ? 1 : (3 + (image.hasAlphaChannel() ? 1 : 0));
	addRow(fileForm, tr("Pixel format"), tr("%1, %2 bits per pixel, %3 bits per channel%4").
		arg(channelCount == 1 ? tr("1 channel") : tr("%1 channels").arg(channelCount)).
		arg(image.bitPlaneCount()).
		arg(image.bitPlaneCount() / channelCount).
		arg(image.hasAlphaChannel() ? tr(", with transparency") : QString{}));

	if (const QColorSpace colorSpace = image.colorSpace(); colorSpace.isValid())
		addRow(fileForm, tr("Color space"), colorSpace.description());
	else if (!info.iccProfile.isEmpty())
		addRow(fileForm, tr("Color space"), tr("embedded profile, not supported by Qt (%1)").arg(QLocale{}.formattedDataSize(info.iccProfile.size())));
	else if (info.exifAdobeRgb)
		addRow(fileForm, tr("Color space"), tr("Adobe RGB (declared in EXIF)"));
	if (info.capture.colorSpace)
		addRow(fileForm, tr("EXIF color space"), ImageMetadata::exifCodeText(*info.capture.colorSpace, ImageMetadata::colorSpaceName));

	if (info.fileSize > 0)
	{
		// The file holds every frame, so its size is spread over the pixels of all of them.
		const double encodedPixels = (double)image.width() * image.height() * frameCount;
		const double compressedBitsPerPixel = 8.0 * (double)info.fileSize / encodedPixels;

		addRow(fileForm, tr("Compressed size"), tr("%1 bits/pixel").arg(compressedBitsPerPixel, 0, 'f', 2));
		addRow(fileForm, tr("Compression ratio"), tr("%1:1 (vs. uncompressed %2 bpp)").
			arg(image.bitPlaneCount() / compressedBitsPerPixel, 0, 'f', 1).arg(image.bitPlaneCount()));
	}

	QLabel* pathLabel = addRow(fileForm, tr("Path"), imagePath);
	// Wrapped: a deep path breaks after each separator.
	// Capped: QLabel never breaks inside one component, whose width would otherwise be the dialog's minimum.
	pathLabel->setWordWrap(true);
	pathLabel->setMaximumWidth(fontMetrics().horizontalAdvance(u'x') * 80); // The width QTextDocument wraps to

	QWidget* generalPage = new QWidget(this);
	QVBoxLayout* generalLayout = new QVBoxLayout(generalPage);
	generalLayout->setContentsMargins({}); // The dialog's layout has the margins: alone, the page shows without a tab bar
	generalLayout->addLayout(fileForm);

	if (info.jpegTraits)
		generalLayout->addWidget(createJpegGroup(*info.jpegTraits));

	if (!delaysMs.empty())
	{
		const int totalMs = std::accumulate(delaysMs.begin(), delaysMs.end(), 0);
		const std::vector<DelayRun> runs = collapseDelayRuns(delaysMs);

		QGroupBox* animationGroup = new QGroupBox(tr("Animation"), this);
		QFormLayout* animationForm = new QFormLayout(animationGroup);

		addRow(animationForm, tr("Frames"), QString::number(frameCount));
		addRow(animationForm, tr("Duration"), tr("%1 s").arg(totalMs / 1000.0, 0, 'f', 2));
		// The delays Qt reports, which are what actually plays: it clamps anything under 20 ms up to 100 ms.
		addRow(animationForm, tr("Average rate"), tr("%1 FPS").arg(frameCount * 1000.0 / totalMs, 0, 'f', 1));

		// Reported, not honored: the viewer always loops forever.
		const QString loops = info.loopCount < 0 ? tr("forever") : (info.loopCount == 0 ? tr("once") : tr("%1 times").arg(info.loopCount));
		addRow(animationForm, tr("Loops"), loops);

		if (runs.size() == 1)
			addRow(animationForm, tr("Frame delay"), tr("%1 ms").arg(runs.front().delayMs));
		else
		{
			const auto [shortest, longest] = std::minmax_element(delaysMs.begin(), delaysMs.end());
			addRow(animationForm, tr("Frame delay"), tr("%1 - %2 ms").arg(*shortest).arg(*longest));

			animationForm->addRow(new CFrameDelayBar{ delaysMs, animationGroup });

			QStringList breakdown;
			for (const DelayRun& run : runs)
			{
				breakdown += run.firstFrame == run.lastFrame
					? tr("frame %1: %2 ms").arg(run.firstFrame).arg(run.delayMs)
					: tr("frames %1-%2: %3 ms").arg(run.firstFrame).arg(run.lastFrame).arg(run.delayMs);
			}

			QLabel* breakdownLabel = new QLabel(breakdown.join('\n'), animationGroup);
			breakdownLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

			// Scrolled rather than shown whole: a file whose every frame differs would otherwise size the dialog off-screen.
			QScrollArea* breakdownArea = new QScrollArea(animationGroup);
			breakdownArea->setWidget(breakdownLabel);
			breakdownArea->setWidgetResizable(true);
			breakdownArea->setFrameShape(QFrame::NoFrame);
			breakdownArea->setMaximumHeight(fontMetrics().height() * 8);
			animationForm->addRow(breakdownArea);
		}

		generalLayout->addWidget(animationGroup);
	}
	generalLayout->addStretch();

	// The capture groups on a page of their own: the general page with them would not fit a small screen
	QTabWidget* tabs = new QTabWidget(this);
	tabs->setDocumentMode(true);
	tabs->setTabBarAutoHide(true);
	tabs->addTab(generalPage, tr("General"));
	if (const std::vector<ImageMetadata::MetadataGroup> photoGroups = ImageMetadata::captureGroups(info.capture); !photoGroups.empty())
		tabs->addTab(createGroupsPage(photoGroups), tr("Photo"));
	if (!info.exif.entries.empty())
		tabs->addTab(createExifTree(info.exif), tr("EXIF"));

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addWidget(tabs);

	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);
}

} // namespace
