#pragma once

#include "plugininterface/cfileviewer.h"


// Submodule includes
#include "widgets/cimageviewerwidget.h"


DISABLE_COMPILER_WARNINGS
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <memory>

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
	void resizeEvent(QResizeEvent* event) override;

private:
	void loadPendingFile();
	void requestThumbnail(const QString& path);
	// Also cancels a pending load
	void unloadPreview();
	void showPlaceholder(const QString& text);

private:
	CPluginProxy& _proxy;
	CSystemPreviewer* _previewer = nullptr;
	CImageViewerWidget* _thumbnailView = nullptr; // Shown once its thumbnail arrives
	QLabel* _placeholder = nullptr; // Above the previewer and the thumbnail view
	QTimer _loadTimer;
	QString _pendingPath;
	// The thumbnail being extracted. The worker holds it weakly: a result for a request already gone is dropped.
	std::shared_ptr<CImageViewerWidget::PendingImage> _thumbnailRequest;
};
