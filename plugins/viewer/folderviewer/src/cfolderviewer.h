#pragma once

#include "plugininterface/cfileviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <memory>

class CCollapsibleSection;
class CFileTypeBreakdown;
class CLabelElided;
class CPluginProxy;
class CThumbnailGrid;
struct FolderSummary;

class QScrollArea;

// Shows what a folder contains: a summary of its direct contents, then collapsible sections. A collapsed section does no work.
class CFolderViewer final : public CFileViewer
{
public:
	explicit CFolderViewer(CPluginProxy& proxy);

	void closeFile() override;

protected:
	QString tryLoadFile(const QString& path) override;

private:
	// Its identity stands for the listing being waited for
	struct ListingToken {};

	void showSummary(FolderSummary summary);
	// Hides everything but the text
	void showMessage(const QString& text);

private:
	CPluginProxy& _proxy;
	QScrollArea* _scrollArea = nullptr;
	CLabelElided* _summaryLabel = nullptr;
	CFileTypeBreakdown* _typeBreakdown = nullptr;
	CThumbnailGrid* _thumbnailGrid = nullptr;
	CCollapsibleSection* _thumbnailGridSection = nullptr;
	// The pool's task holds it weakly
	std::shared_ptr<ListingToken> _listingToken;
	QTimer _slowListingTimer; // Until it fires, the previous folder stays on display: clearing it for every quick listing would flicker
};
