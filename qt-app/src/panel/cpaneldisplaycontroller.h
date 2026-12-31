#pragma once

#include "viewerwindow/cviewerpage.h"


#include <optional>

class CPanelWidget;
class QStackedWidget;

class CPanelDisplayController
{
public:
	void setPanelStackedWidget(QStackedWidget* widget);
	void setPanelWidget(CPanelWidget* panelWidget);
	[[nodiscard]] CPanelWidget* panelWidget() const;

	// Shown in place of the panel widget. Requires setPanelStackedWidget().
	[[nodiscard]] CViewerPage& quickView() { return *_quickView; }

private:
	QStackedWidget* _panelStackedWidget = nullptr;
	CPanelWidget* _panelWidget = nullptr;
	std::optional<CViewerPage> _quickView;
};
