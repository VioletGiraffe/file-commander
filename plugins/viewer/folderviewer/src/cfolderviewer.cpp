#include "cfolderviewer.h"

#include "ccontactsheet.h"
#include "cfiletypebreakdown.h"
#include "foldersummary.h"

#include "filelist/filetimetext.h"
#include "plugininterface/cpluginproxy.h"


// Submodule includes
#include "directoryscan/thinioqstring.h"
#include "qtcore_helpers/displayformatting.hpp"
#include "widgets/ccollapsiblesection.h"
#include "widgets/clabelelided.h"


DISABLE_COMPILER_WARNINGS
#include <QScrollArea>
#include <QSettings>
#include <QStringList>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <expected>
#include <utility>

#define KEY_CONTACT_SHEET_EXPANDED QStringLiteral("Plugins/folderviewer/ContactSheetExpanded")

static constexpr std::chrono::milliseconds SlowListingDelay{ 200 };

CFolderViewer::CFolderViewer(CPluginProxy& proxy) :
	_proxy{ proxy },
	_scrollArea{ new QScrollArea(this) }
{
	auto* content = new QWidget;
	_summaryLabel = new CLabelElided(content);
	_summaryLabel->setTextFormat(Qt::PlainText);
	_summaryLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	_typeBreakdown = new CFileTypeBreakdown(content);
	_contactSheet = new CContactSheet(proxy);
	_contactSheetSection = new CCollapsibleSection(_contactSheet, content);

	auto* contentLayout = new QVBoxLayout(content);
	contentLayout->addWidget(_summaryLabel);
	contentLayout->addWidget(_typeBreakdown);
	contentLayout->addWidget(_contactSheetSection);
	contentLayout->addStretch();

	_scrollArea->setWidget(content);
	_scrollArea->setWidgetResizable(true);
	_scrollArea->setFrameShape(QFrame::NoFrame);
	_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	setFocusProxy(_scrollArea);

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->addWidget(_scrollArea);

	_contactSheetSection->setExpanded(QSettings{}.value(KEY_CONTACT_SHEET_EXPANDED, true).toBool());
	_contactSheet->setActive(_contactSheetSection->isExpanded());
	connect(_contactSheetSection, &CCollapsibleSection::expandedChanged, this, [this](const bool expanded) {
		QSettings{}.setValue(KEY_CONTACT_SHEET_EXPANDED, expanded);
		_contactSheet->setActive(expanded);
	});

	_slowListingTimer.setSingleShot(true);
	_slowListingTimer.setInterval(SlowListingDelay);
	connect(&_slowListingTimer, &QTimer::timeout, this, [this] { showMessage(tr("Listing the folder...")); });

	showMessage({});
}

void CFolderViewer::closeFile()
{
	if (_listingToken)
	{
		_listingToken.reset();
		_slowListingTimer.stop();
		showMessage(tr("The folder was closed"));
	}
	_contactSheet->stop();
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

		proxy->execOnUiThread([this, weakToken, summary = std::move(summary)] {
			// The viewer holds the only lasting reference: a live token means that the viewer is alive and still waits for this listing
			if (weakToken.expired())
				return;

			_listingToken.reset();
			_slowListingTimer.stop();
			if (summary)
				showSummary(*summary);
			else
			{
				showMessage({});
				showLoadError(tr("Cannot list the folder: %1").arg(summary.error()));
			}
		});
	});
	return {};
}

void CFolderViewer::showSummary(FolderSummary summary)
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
	_contactSheetSection->setTitle(images + videos > 0 ? tr("Contact sheet (images: %1, videos: %2)").arg(images).arg(videos) : tr("Contact sheet"));
	_contactSheetSection->setVisible(!summary.contactSheetSource.empty());
	_contactSheet->setSource(std::move(summary.contactSheetSource));
}

void CFolderViewer::showMessage(const QString& text)
{
	_summaryLabel->setText(text);
	_typeBreakdown->hide();
	_contactSheetSection->hide();
	_contactSheet->stop();
}
