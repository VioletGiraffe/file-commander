#include "csettingspageoperations.h"

#include "settings.h"


DISABLE_COMPILER_WARNINGS
#include "ui_csettingspageoperations.h"

#include <QSettings>
RESTORE_COMPILER_WARNINGS

CSettingsPageOperations::CSettingsPageOperations(QWidget *parent) :
	CSettingsPage(parent),
	ui(new Ui::CSettingsPageOperations)
{
	ui->setupUi(this);
	QSettings s;
	ui->_cbPromptForCopyOrMove->setChecked(s.value(KEY_OPERATIONS_ASK_FOR_COPY_MOVE_CONFIRMATION, OPERATIONS_ASK_FOR_COPY_MOVE_CONFIRMATION_DEFAULT).toBool());
}

CSettingsPageOperations::~CSettingsPageOperations()
{
	delete ui;
}

void CSettingsPageOperations::acceptSettings()
{
	QSettings s;
	s.setValue(KEY_OPERATIONS_ASK_FOR_COPY_MOVE_CONFIRMATION, ui->_cbPromptForCopyOrMove->isChecked());
}
