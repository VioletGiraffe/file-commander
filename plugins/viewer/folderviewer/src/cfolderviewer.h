#pragma once

#include "plugininterface/cfileviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <memory>

class CCollapsibleSection;
class CFileTypeBreakdown;
class CFolderSizes;
class CLabelElided;
class CPluginProxy;
class CReadmeView;
class CThreadPool;
class CThumbnailGrid;
struct FolderSummary;

class QScrollArea;

// Shows what a folder contains: a summary of its direct contents, then collapsible sections. A collapsed section does no work.
class CFolderViewer final : public CFileViewer
{
public:
	// sizeScanPool: see CFolderSizes
	CFolderViewer(CPluginProxy& proxy, CThreadPool& sizeScanPool);

	void closeFile() override;

protected:
	QString tryLoadFile(const QString& path) override;

private:
	// Its identity stands for the listing being waited for
	struct ListingToken {};

	// scanSizesUnasked: see CFolderSizes::setSource()
	void showSummary(FolderSummary summary, bool scanSizesUnasked);
	// Hides everything but the text
	void showMessage(const QString& text);

private:
	CPluginProxy& _proxy;
	QScrollArea* _scrollArea = nullptr;
	CLabelElided* _summaryLabel = nullptr;
	CFileTypeBreakdown* _typeBreakdown = nullptr;
	CThumbnailGrid* _thumbnailGrid = nullptr;
	CCollapsibleSection* _thumbnailGridSection = nullptr;
	CReadmeView* _readmeView = nullptr;
	CCollapsibleSection* _readmeSection = nullptr;
	CFolderSizes* _folderSizes = nullptr;
	CCollapsibleSection* _folderSizesSection = nullptr;
	// The pool's task holds it weakly
	std::shared_ptr<ListingToken> _listingToken;
	QTimer _slowListingTimer; // Until it fires, the previous folder stays on display: clearing it for every quick listing would flicker
};
