#pragma once

#include "plugininterface/cfileviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QTimer>
RESTORE_COMPILER_WARNINGS

class CSystemPreviewer;

class QLabel;

// Shows a file in the operating system's previewer (CSystemPreviewer)
class CSystemPreviewViewer final : public CFileViewer
{
public:
	CSystemPreviewViewer();

	void closeFile() override;

protected:
	QString tryLoadFile(const QString& path) override;
	void resizeEvent(QResizeEvent* event) override;

private:
	void loadPendingFile();
	// Also cancels a pending load
	void unloadPreview();
	void showPlaceholder(const QString& text);

private:
	CSystemPreviewer* _previewer = nullptr;
	QLabel* _placeholder = nullptr; // Above the previewer
	QTimer _loadTimer;
	QString _pendingPath;
};
