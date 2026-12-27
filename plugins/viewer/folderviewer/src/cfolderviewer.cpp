#include "cfolderviewer.h"

#include "cfiletypebreakdown.h"
#include "cfoldersizes.h"
#include "creadmeview.h"
#include "cthumbnailgrid.h"
#include "foldersummary.h"

#include "filelist/filetimetext.h"
#include "plugininterface/cpluginproxy.h"


// Submodule includes
#include "directoryscan/thinioqstring.h"
#include "qt_paths.hpp" // thin_io
#include "qtcore_helpers/displayformatting.hpp"
#include "system/storagespeed.hpp"
#include "widgets/ccollapsiblesection.h"
#include "widgets/clabelelided.h"


DISABLE_COMPILER_WARNINGS
#include <QDir>
#include <QScrollArea>
#include <QSettings>
#include <QStorageInfo>
#include <QStringList>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <expected>
#include <filesystem>
#include <system_error>
#include <utility>

#define KEY_THUMBNAILS_EXPANDED QStringLiteral("Plugins/folderviewer/ThumbnailsExpanded")
#define KEY_README_EXPANDED QStringLiteral("Plugins/folderviewer/ReadmeExpanded")
#define KEY_SIZES_EXPANDED QStringLiteral("Plugins/folderviewer/SizesExpanded")

static constexpr std::chrono::milliseconds SlowListingDelay{ 200 };

// Only on an internal SSD or a RAM disk, and not for a whole volume. A recursive scan is slow on a hard disk, an external or a network
// drive, and disturbs other work there. Storage of an unknown kind, such as Btrfs, counts as slow too.
// Accesses the disk.
[[nodiscard]] static bool sizesMayBeScannedUnasked(const QString& folder)
{
	// The folder can be a link to another volume. Not QDir::canonicalPath(): it does not resolve junctions.
	std::error_code error;
	const std::filesystem::path resolvedFolder = std::filesystem::canonical(thin_io::native_path(folder).data(), error);
	if (error || storageSpeedForPath(resolvedFolder) != StorageSpeed::FastRandomAccess)
		return false;

	const QString resolvedPath = QDir::fromNativeSeparators(thin_io::to_qstring(resolvedFolder.native()));
	return QDir::cleanPath(QStorageInfo{ resolvedPath }.rootPath()) != resolvedPath;
}

// Keeps the content active only while its section is expanded, and the section's state in the settings
template <typename Content>
static void bindToSection(Content* const content, CCollapsibleSection& section, const QString& settingsKey)
{
	section.setExpanded(QSettings{}.value(settingsKey, true).toBool());
	content->setActive(section.isExpanded());
	QObject::connect(&section, &CCollapsibleSection::expandedChanged, content, [content, settingsKey](const bool expanded) {
		QSettings{}.setValue(settingsKey, expanded);
		content->setActive(expanded);
	});
}

CFolderViewer::CFolderViewer(CPluginProxy& proxy, CThreadPool& sizeScanPool) :
	_proxy{ proxy },
	_scrollArea{ new QScrollArea(this) }
{
	auto* content = new QWidget;
	_summaryLabel = new CLabelElided(content);
	_summaryLabel->setTextFormat(Qt::PlainText);
	_summaryLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	_typeBreakdown = new CFileTypeBreakdown(content);
	_thumbnailGrid = new CThumbnailGrid(proxy);
	_thumbnailGridSection = new CCollapsibleSection(_thumbnailGrid, content);
	_readmeView = new CReadmeView(proxy);
	_readmeSection = new CCollapsibleSection(_readmeView, content);
	_folderSizes = new CFolderSizes(sizeScanPool);
	_folderSizesSection = new CCollapsibleSection(_folderSizes, content);

	auto* contentLayout = new QVBoxLayout(content);
	auto* summaryLayout = new QVBoxLayout;
	const QMargins margins = contentLayout->contentsMargins();
	contentLayout->setContentsMargins(0, margins.top(), 0, margins.bottom());
	summaryLayout->setContentsMargins(margins.left(), 0, margins.right(), 0); // The sections set their own
	summaryLayout->addWidget(_summaryLabel);
	summaryLayout->addWidget(_typeBreakdown);
	contentLayout->addLayout(summaryLayout);
	contentLayout->addWidget(_thumbnailGridSection);
	contentLayout->addWidget(_readmeSection);
	contentLayout->addWidget(_folderSizesSection);
	contentLayout->addStretch();

	_scrollArea->setWidget(content);
	_scrollArea->setWidgetResizable(true);
	_scrollArea->setFrameShape(QFrame::NoFrame);
	_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	setFocusProxy(_scrollArea);

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->addWidget(_scrollArea);

	bindToSection(_thumbnailGrid, *_thumbnailGridSection, KEY_THUMBNAILS_EXPANDED);
	bindToSection(_readmeView, *_readmeSection, KEY_README_EXPANDED);
	bindToSection(_folderSizes, *_folderSizesSection, KEY_SIZES_EXPANDED);
	connect(_folderSizes, &CFolderSizes::titleChanged, _folderSizesSection, &CCollapsibleSection::setTitle);

	_slowListingTimer.setSingleShot(true);
	_slowListingTimer.setInterval(SlowListingDelay);
	connect(&_slowListingTimer, &QTimer::timeout, this, [this] { showMessage(tr("Listing the folder...")); });

	showMessage({});
}

void CFolderViewer::closeFile()
{
	_folderSizes->stopAndWait(); // Before showMessage(), which drops the scan without waiting for it
	if (_listingToken)
	{
		_listingToken.reset();
		_slowListingTimer.stop();
		showMessage(tr("The folder was closed"));
	}
	_thumbnailGrid->stop();
	_readmeView->stop();
}

QString CFolderViewer::tryLoadFile(const QString& path)
{
	const QString folder = path.endsWith('/') ? path : QString{ path + '/' };
	_listingToken = std::make_shared<ListingToken>();
	_slowListingTimer.start();

	_proxy.enqueue([this, proxy = &_proxy, folder, weakToken = std::weak_ptr{ _listingToken }] {
		// Superseded while queued
		if (weakToken.expired())
			return;

		std::expected<FolderSummary, QString> summary;
		if (const auto entries = listDirectoryWithDetails(folder))
			summary = summarizeFolder(folder, *entries);
		else
			summary = std::unexpected{ QString::fromStdString(thin_io::format_filesystem_error(entries.error())) };

		const bool scanSizesUnasked = summary && sizesMayBeScannedUnasked(folder);

		proxy->execOnUiThread([this, weakToken, scanSizesUnasked, summary = std::move(summary)] {
			// The viewer holds the only lasting reference: a live token means that the viewer is alive and still waits for this listing
			if (weakToken.expired())
				return;

			_listingToken.reset();
			_slowListingTimer.stop();
			if (summary)
				showSummary(*summary, scanSizesUnasked);
			else
			{
				showMessage({});
				showLoadError(tr("Cannot list the folder: %1").arg(summary.error()));
			}
		});
	});
	return {};
}

void CFolderViewer::showSummary(FolderSummary summary, const bool scanSizesUnasked)
{
	if (summary.files == 0 && summary.folders == 0)
	{
		showMessage(tr("The folder is empty"));
		return;
	}

	QStringList lines{ tr("Files: %1 (%2)   Folders: %3").arg(summary.files).arg(fileSizeToString(summary.filesSize)).arg(summary.folders) };
	const auto datedItemText = [](const FolderSummary::DatedItem& item) { return QString{ fileTimeText(item.modificationTime, FileTimeTextLength::Long) + "   " + item.name }; };
	if (summary.newest)
		lines.push_back(tr("Newest: ") + datedItemText(*summary.newest));
	if (summary.oldest)
		lines.push_back(tr("Oldest: ") + datedItemText(*summary.oldest));
	_summaryLabel->setText(lines.join('\n'));

	_typeBreakdown->setCategories(summary.categories);
	_typeBreakdown->setVisible(summary.files > 0);

	const uint64_t images = summary.totals(FileCategory::Image).files, videos = summary.totals(FileCategory::Video).files;
	_thumbnailGridSection->setTitle(images + videos > 0 ? tr("Thumbnails (images: %1, videos: %2)").arg(images).arg(videos) : tr("Thumbnails"));
	_thumbnailGridSection->setVisible(!summary.thumbnailGridSource.empty());
	_thumbnailGrid->setSource(std::move(summary.thumbnailGridSource));

	_readmeSection->setVisible(summary.readme.has_value());
	if (summary.readme)
		_readmeSection->setTitle(summary.readme->file.path.sliced(summary.readme->file.path.lastIndexOf('/') + 1));
	_readmeView->setFile(std::move(summary.readme));

	_folderSizesSection->show();
	_folderSizes->setSource(std::move(summary.sizesSource), scanSizesUnasked);
}

void CFolderViewer::showMessage(const QString& text)
{
	_summaryLabel->setText(text);
	_typeBreakdown->hide();
	_thumbnailGridSection->hide();
	_thumbnailGrid->stop();
	_readmeSection->hide();
	_readmeView->stop();
	_folderSizesSection->hide();
	_folderSizes->setSource({}, false);
}
