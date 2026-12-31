#include "cviewerpage.h"

#include "plugininterface/cfilecommanderviewerplugin.h"
#include "plugininterface/cfileviewer.h"


DISABLE_COMPILER_WARNINGS
#include <QStackedWidget>
RESTORE_COMPILER_WARNINGS

CViewerPage::CViewerPage(QStackedWidget& stackedWidget) :
	_stackedWidget{ stackedWidget }
{
}

void CViewerPage::showFile(CFileCommanderViewerPlugin& plugin, const QString& filePath)
{
	if (_plugin != &plugin)
	{
		close();

		_viewer = plugin.createViewer().release(); // The stacked widget owns it from here
		_viewer->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored); // Keeps the stacked widget's size hint independent of the content
		_stackedWidget.addWidget(_viewer);
		_stackedWidget.setCurrentWidget(_viewer);
		_plugin = &plugin;
	}

	_viewer->loadFile(filePath);
	_filePath = filePath;
}

void CViewerPage::close()
{
	if (!isOpen())
		return;

	delete _viewer; // The stacked widget drops a deleted child
	_viewer = nullptr;
	_plugin = nullptr;
	_filePath.clear();
	_stackedWidget.setCurrentIndex(0);
}
