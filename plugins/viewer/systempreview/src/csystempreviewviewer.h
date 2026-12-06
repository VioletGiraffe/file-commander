#pragma once

#include "plugininterface/cfileviewer.h"


// Submodule includes
#include "widgets/cimageviewerwidget.h"


DISABLE_COMPILER_WARNINGS
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <memory>
#include <optional>

class CPluginProxy;
class CSystemPreviewer;

class QLabel;

// Shows a file in the operating system's previewer (CSystemPreviewer), or else the system's thumbnail of it
class CSystemPreviewViewer final : public CFileViewer
{
public:
	explicit CSystemPreviewViewer(CPluginProxy& proxy);

	void closeFile() override;

protected:
	QString tryLoadFile(const QString& path) override;
	bool event(QEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;

private:
	struct ThumbnailRequest
	{
		std::optional<CImageViewerWidget::PendingImage> newFile; // Empty for a larger thumbnail of the displayed file
	};

	void loadPendingFile();
	void requestThumbnail(const QString& path, bool ofDisplayedFile);
	[[nodiscard]] int wantedThumbnailSize() const;
	// The viewer wants more pixels than both the displayed thumbnail and the last request for it, and the file may have more
	[[nodiscard]] bool thumbnailOutgrown() const;
	// Also cancels a pending load
	void unloadPreview();
	void showPlaceholder(const QString& text);

private:
	CPluginProxy& _proxy;
	CSystemPreviewer* _previewer = nullptr;
	CImageViewerWidget* _thumbnailView = nullptr; // Shown once its thumbnail arrives
	QLabel* _placeholder = nullptr; // Above the previewer and the thumbnail view
	QTimer _loadTimer;
	QTimer _growthTimer; // Requests a larger thumbnail once the viewer has stopped growing
	QString _pendingPath;
	QString _thumbnailPath; // The displayed thumbnail's file; empty while none is displayed
	int _thumbnailRequestedSize = 0; // Of the last request
	bool _noLargerThumbnail = false; // The last request came back smaller than asked: the file has no larger thumbnail
	// The thumbnail being extracted. The worker holds it weakly: a result for a request already gone is dropped.
	std::shared_ptr<ThumbnailRequest> _thumbnailRequest;
};
