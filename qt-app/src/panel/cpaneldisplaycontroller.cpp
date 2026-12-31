#include "cpaneldisplaycontroller.h"

#include "cpanelwidget.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QStackedWidget>
RESTORE_COMPILER_WARNINGS

void CPanelDisplayController::setPanelStackedWidget(QStackedWidget* widget)
{
	_panelStackedWidget = widget;
	_quickView.emplace(*widget);
}

void CPanelDisplayController::setPanelWidget(CPanelWidget* panelWidget)
{
	assert_and_return_r(panelWidget, );
	assert_and_return_r(_panelStackedWidget, );

	// Removing the old widget, if any
	if (_panelWidget)
		_panelStackedWidget->removeWidget(_panelWidget);

	_panelWidget = panelWidget;

	_panelStackedWidget->insertWidget(0, panelWidget);
	if (!_quickView->isOpen())
		_panelStackedWidget->setCurrentIndex(0);

	// Sanity check
	assert_r(_panelStackedWidget->count() == (_quickView->isOpen() ? 2 : 1));
}

CPanelWidget* CPanelDisplayController::panelWidget() const
{
	return _panelWidget;
}
