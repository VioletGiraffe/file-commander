#include "cmainwindow.h"

#include "panel/cpanelwidget.h"
#include "panel/columns.h"
#include "panel/filelistwidget/cfilelistinteraction.h"
#include "panel/tabviewstates.h"

#include "iconprovider/ciconprovider.h"
#include "progressdialogs/cfileoperationconfirmationprompt.h"
#include "progressdialogs/waitwithprogressdialog.h"

#include "commandoutput/ccommandoutputarea.h"
#include "functionkeybar/cfunctionkeybutton.h"
#include "themes/theme.h"

#include "filessearchdialog/cfilessearchwindow.h"
#include "programseditor/cuserprogramsdialog.h"
#include "programseditor/userprogramsui.h"
#include "tools/cbatchrenamedialog.h"
#include "tools/cduplicatefileswindow.h"
#include "tools/cfilestatswindow.h"
#include "tools/cfoldercomparisonwindow.h"
#include "viewerwindow/cviewerpage.h"
#include "viewerwindow/cviewerwindow.h"
#include "settings/csettingspageedit.h"
#include "settings/csettingspageinterface.h"
#include "settings/csettingspageoperations.h"
#include "settings/csettingspageother.h"
#include "aboutdialog/aboutdialog.h"

#include "version.h"

#include "cfilesystemobject.h"
#include "settings.h"
#include "fileoperationlaunch.h"
#include "filecomparator/cfilecomparator.h"
#include "filecomparator/cfoldercomparison.h"
#include "filesearchengine/filesearchquery.h"
#include "pluginengine/cpluginengine.h"
#include "pluginengine/cthumbnailprovider.h"
#include "plugininterface/cfileviewer.h"
#include "shell/cshell.h"
#include "shell/cshellcommand.h"
#include "shell/terminalcommand.h"
#include "filesystemhelperfunctions.h"
#include "filesystemhelpers/filesystemhelpers.hpp"


// Submodule includes
#include "appdialogs/csettingsdialog.h"
#include "appdialogs/csettingsnotifier.h"
#include "appdialogs/reportbugdialog.h"
#include "appimage/appimagedesktopentry.h"
#include "assert/advanced_assert.h"
#include "dialogs/csimpleprogressdialog.h"
#include "dialogs/messagedialog.h"
#include "fileoperations/centrypath.h"
#include "fileoperations/fileoperationtexts.h"
#include "fileoperations/fileoperationtypes.h"
#include "fileoperationsui/cfileoperationdialog.h"
#include "fileoperationsui/usermessagebox.h"
#include "fs.hpp" // thin_io
#include "logger/cloggerinmemory.h"
#include "qt_paths.hpp" // thin_io
#include "qtcore_helpers/qdatetime_helpers.hpp"
#include "qtcore_helpers/qstring_helpers.hpp"
#include "shelloperations/cshelloperationrunner.h"
#include "texteditorwindow.h"
#include "textfileeditor.h"
#include "theme/cthemecontroller.h"
#include "updaterUI/cupdaterdialog.h"
#include "widgets/clineedit.h"
#include "widgets/cmenubar.h"
#include "widgets/cpersistenceenabler.h"
#include "widgets/widgetutils.h"


DISABLE_COMPILER_WARNINGS
#include "ui_cmainwindow.h"

#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QCursor>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetList>
#include <QWindow>
RESTORE_COMPILER_WARNINGS

#ifdef _WIN32
#include <Windows.h>
#include <CommCtrl.h>
#include <CommonControls.h>
#include <Dbt.h>
#include <shellapi.h>
#include <ShlObj.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>

// Main window settings keys
#define KEY_LEGACY_SPLITTER_STATE QSL("Ui/Splitter")
#define KEY_LAST_ACTIVE_PANEL QSL("Ui/LastActivePanel")

CMainWindow * CMainWindow::_instance = nullptr;

namespace
{
// An application event filter: sees every mouse press before the widget pressed does
class CMousePressObserver final : public QObject
{
public:
	CMousePressObserver(QObject* parent, std::function<void(QWidget*)> onPress) : QObject(parent), _onPress(std::move(onPress))
	{
		qApp->installEventFilter(this);
	}

	~CMousePressObserver() override
	{
		qApp->removeEventFilter(this);
	}

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (event->type() == QEvent::MouseButtonPress && watched->isWidgetType())
			_onPress(static_cast<QWidget*>(watched));
		return false;
	}

private:
	const std::function<void(QWidget*)> _onPress;
};
}

#ifdef _WIN32
static constexpr UINT ShellChangeNotificationMessage = WM_APP + 1;
#endif

#ifdef _WIN32
// Only the native-shell deletion path reports through this; that path is not compiled elsewhere.
namespace
{
void showDeleteItemsError()
{
	if (auto* mainWindow = CMainWindow::get())
		QMessageBox::warning(mainWindow, mainWindow->tr("Error deleting items"), mainWindow->tr("Failed to delete the selected items"));
}
}
#endif

static void showLaunchError(QWidget* parent, const QString& message, const QString& reason)
{
	QMessageBox box{ QMessageBox::Critical, CMainWindow::tr("Error"), message, QMessageBox::Ok, parent };
	box.setInformativeText(reason);
	box.exec();
}

static void launchProgram(QWidget* parent, const OsShell::ProgramInvocation& program)
{
	if (const auto launched = OsShell::runExecutable(program.programPath, program.arguments, program.workingDir); !launched)
		showLaunchError(parent, CMainWindow::tr("Failed to launch %1").arg(toNativeSeparators(program.programPath)), launched.error());
}

CMainWindow::CMainWindow(CController& controller, CPluginEngine& pluginEngine, CShellOperationRunner& shellOperations, CIconProvider& iconProvider,
	CThumbnailProvider& thumbnailProvider, QWidget *parent) noexcept :
	QMainWindow(parent),
	ui(new Ui::CMainWindow),
	_controller(&controller),
	_pluginEngine(pluginEngine),
	_shellOperations(shellOperations),
	_iconProvider(iconProvider),
	_thumbnailProvider(thumbnailProvider)
{
	assert_r(!_instance);
	_instance = this;
	ui->setupUi(this);

	_commandLineEdit = new CLineEdit;
	_commandLineEdit->setSelectAllOnFocus(false); // as the line edit QComboBox makes
	ui->_commandLine->setLineEdit(_commandLineEdit);

	applyTheme();
	connect(&CThemeController::instance(), &CThemeController::themeChanged, this, &CMainWindow::applyTheme);

	_leftPanelDisplayController.setPanelStackedWidget(ui->leftWidget);
	_leftPanelDisplayController.setPanelWidget(ui->leftPanel);

	_rightPanelDisplayController.setPanelStackedWidget(ui->rightWidget);
	_rightPanelDisplayController.setPanelWidget(ui->rightPanel);

	// Headers off: the panels persist column layout and sort per tab
	enablePersistence(this, QSL("UI/MainWindow"), CPersistenceEnabler::Delayed{ true }, CPersistenceEnabler::SetDefaultSize{ true }, CPersistenceEnabler::PersistViewHeaders{ false });

	QSplitterHandle * handle = ui->splitter->handle(1);
	handle->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(handle, &QSplitterHandle::customContextMenuRequested, this, &CMainWindow::splitterContextMenuRequested);

	connect(ui->_commandLine, &CHistoryComboBox::itemActivated, this, &CMainWindow::executeCommand);

	_commandLineCompleter.setCaseSensitivity(Qt::CaseInsensitive);
	_commandLineCompleter.setCompletionMode(QCompleter::InlineCompletion);
	_commandLineCompleter.setCompletionColumn(NameColumn);
	ui->_commandLine->setCompleter(&_commandLineCompleter);
	ui->_commandLine->setClearEditorOnItemActivation(true);
	ui->_commandLine->installEventFilter(this);

	_uiThreadTimer = new QTimer{ this };
	_historyAutosaveTimer = new QTimer{ this };

	initCore();

	// Check for updates
	QSettings s;
	if (s.value(KEY_OTHER_CHECK_FOR_UPDATES_AUTOMATICALLY, true).toBool() &&
		s.value(KEY_LAST_UPDATE_CHECK_TIMESTAMP, fromTime_t(1)).toDateTime().msecsTo(QDateTime::currentDateTime()) >= 1000LL * 3600LL * 24LL)
	{
		s.setValue(KEY_LAST_UPDATE_CHECK_TIMESTAMP, QDateTime::currentDateTime());
		auto* dlg = new CUpdaterDialog(this, REPO_NAME, RELEASE_ASSET_NAME, VERSION_STRING, true);
		connect(dlg, &QDialog::rejected, dlg, &QDialog::deleteLater);
		connect(dlg, &QDialog::accepted, dlg, &QDialog::deleteLater);
	}
}

CMainWindow::~CMainWindow() noexcept
{
#ifdef _WIN32
	if (_shellNotificationId != 0)
		::SHChangeNotifyDeregister(_shellNotificationId);
#endif

	_uiThreadTimer->disconnect();
	_historyAutosaveTimer->disconnect();

	// main() destroys the plugin engine and the controller after this window:
	// - viewers are plugin code;
	// - a Statistics window's scan runs on the controller's statistics pool.
	for (QMainWindow* window : std::exchange(_toolWindows, {}))
		delete window;

	_instance = nullptr;
	delete ui;
}

CMainWindow *CMainWindow::get()
{
	return _instance;
}

void CMainWindow::updateInterface()
{
	// Migration: older settings held the splitter state under this key; CPersistenceEnabler persists it now, and its own entry wins on show
	QSettings s;
	ui->splitter->restoreState(s.value(KEY_LEGACY_SPLITTER_STATE).toByteArray());
	s.remove(KEY_LEGACY_SPLITTER_STATE);

	ui->_commandLine->setSettingsKeyForHistoryPersistence(KEY_LAST_COMMANDS_EXECUTED);
	ui->_commandLine->lineEdit()->clear();

	show();

	if ((windowState() & Qt::WindowFullScreen) != 0)
		ui->actionFull_screen_mode->setChecked(true);

	const Panel lastActivePanel = _controller->activePanelPosition();
	if (lastActivePanel == Panel::LeftPanel)
		ui->leftPanel->setFocusToFileList();
	else
		ui->rightPanel->setFocusToFileList();

	AppImageDesktopEntry::offerOnce(this);
}

void CMainWindow::applyTheme()
{
	const Theme& theme = appliedTheme();
	const ThemeMetrics& metrics = theme.metrics;

	// Each row has its own margins: the function key bar may reach the window's edges
	ui->verticalLayout->setContentsMargins(0, 0, 0, 0);
	// Half the margin at the top: the menu bar is above
	ui->panelsLayout->setContentsMargins(metrics.windowMargin, metrics.windowMargin / 2, metrics.windowMargin, 0);
	ui->commandLineLayout->setContentsMargins(metrics.commandLineMargin, 0, metrics.commandLineMargin, 0);
	ui->buttons->setContentsMargins(metrics.functionKeyBarMargin, 0, metrics.functionKeyBarMargin, metrics.functionKeyBarMargin);
	ui->buttons->setSpacing(metrics.functionKeySpacing);

	ui->splitter->setHandleWidth(metrics.panelGap);
	ui->verticalSplitter->setHandleWidth(metrics.panelGap);

	for (CFunctionKeyButton* button : { ui->btnView, ui->btnEdit, ui->btnCopy, ui->btnMove, ui->btnNewFolder, ui->btnDelete })
		button->setForm(theme.functionKeys);

	std::optional<CMenuBar::LabelColors> menuBarLabels;
	if (theme.menuBarMnemonicColor.isValid())
		menuBarLabels = CMenuBar::LabelColors{ .text = theme.palette.text, .mnemonic = theme.menuBarMnemonicColor };
	ui->menubar->setLabelColors(menuBarLabels);

	std::optional<CLineEdit::BlockCursor> blockCursor;
	if (theme.commandLineBlockCursor)
		blockCursor = CLineEdit::BlockCursor{ .fill = theme.palette.accent, .text = theme.palette.surface, .glowRadius = metrics.glowRadius };
	_commandLineEdit->setBlockCursor(blockCursor);
}

void CMainWindow::initButtons()
{
	ui->btnView->setCaption(QSL("F3"), tr("View"));
	ui->btnEdit->setCaption(QSL("F4"), tr("Edit"));
	ui->btnCopy->setCaption(QSL("F5"), tr("Copy"));
	ui->btnMove->setCaption(QSL("F6"), tr("Move"));
	ui->btnNewFolder->setCaption(QSL("F7"), tr("New Folder"));
	ui->btnDelete->setCaption(QSL("F8"), tr("Delete"));

	connect(ui->btnView, &QPushButton::clicked, this, [this] { shiftKeyHeld() ? viewFileInTextViewer() : viewFile(); });
	new QShortcut(QKeySequence(QSL("F3")), this, this, &CMainWindow::viewFile, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Shift+F3")), this, this, &CMainWindow::viewFileInTextViewer, Qt::WidgetWithChildrenShortcut);

	connect(ui->btnEdit, &QPushButton::clicked, this, [this] { shiftKeyHeld() ? editFileInBuiltInEditor() : editFile(); });
	new QShortcut(QKeySequence(QSL("F4")), this, this, &CMainWindow::editFile, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Shift+F4")), this, this, &CMainWindow::editFileInBuiltInEditor, Qt::WidgetWithChildrenShortcut);

	connect(ui->btnCopy, &QPushButton::clicked, this, [this] { copySelectedFiles(shiftKeyHeld() ? TransferPrompt::Always : TransferPrompt::AsConfigured); });
	new QShortcut(QKeySequence(QSL("F5")), this, this, [this] { copySelectedFiles(TransferPrompt::AsConfigured); }, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Shift+F5")), this, this, [this] { copySelectedFiles(TransferPrompt::Always); }, Qt::WidgetWithChildrenShortcut);

	connect(ui->btnMove, &QPushButton::clicked, this, [this] { moveSelectedFiles(shiftKeyHeld() ? TransferPrompt::Always : TransferPrompt::AsConfigured); });
	new QShortcut(QKeySequence(QSL("F6")), this, this, [this] { moveSelectedFiles(TransferPrompt::AsConfigured); }, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Shift+F6")), this, this, [this] { moveSelectedFiles(TransferPrompt::Always); }, Qt::WidgetWithChildrenShortcut);

	connect(ui->btnNewFolder, &QPushButton::clicked, this, [this] { shiftKeyHeld() ? createFile() : createFolder(); });
	new QShortcut(QKeySequence(QSL("F7")),       this, this, &CMainWindow::createFolder, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Shift+F7")), this, this, &CMainWindow::createFile, Qt::WidgetWithChildrenShortcut);

	connect(ui->btnDelete, &QPushButton::clicked, this, [this] { shiftKeyHeld() ? deleteFilesIrrevocably() : deleteFiles(); });
	connect(ui->btnDelete, &QPushButton::customContextMenuRequested, this, &CMainWindow::showTrashContextMenu);
	new QShortcut(QKeySequence(QSL("F8")),     this, this, &CMainWindow::deleteFiles, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Delete")), this, this, &CMainWindow::deleteFiles, Qt::WidgetWithChildrenShortcut);
#ifdef __APPLE__
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Backspace), this, this, &CMainWindow::deleteFiles, Qt::WidgetWithChildrenShortcut);
#endif
	new QShortcut(QKeySequence(QSL("Shift+F8")), this, this, &CMainWindow::deleteFilesIrrevocably, Qt::WidgetWithChildrenShortcut);
	new QShortcut(QKeySequence(QSL("Shift+Delete")), this, this, &CMainWindow::deleteFilesIrrevocably, Qt::WidgetWithChildrenShortcut);

	// Command line
	new QShortcut(QKeySequence(QSL("Ctrl+E")), this, this, &CMainWindow::selectPreviousCommandInTheCommandLine, Qt::WidgetWithChildrenShortcut);

	// Buttons whose label reflects their Shift-modified action while Shift is held (mirrors the Shift+F* shortcuts above)
	_shiftCaptions = {
		{ ui->btnView,      ui->btnView->label(),      tr("View as text") },
		{ ui->btnEdit,      ui->btnEdit->label(),      tr("Built-in editor") },
		{ ui->btnCopy,      ui->btnCopy->label(),      tr("Copy...") },
		{ ui->btnMove,      ui->btnMove->label(),      tr("Move...") },
		{ ui->btnNewFolder, ui->btnNewFolder->label(), tr("New File") },
		{ ui->btnDelete,    ui->btnDelete->label(),    tr("Delete permanently") }
	};

	connect(&ui->leftPanel->fileListInteraction(),  &CFileListInteraction::shiftStateChanged, this, &CMainWindow::setShiftCaptions);
	connect(&ui->rightPanel->fileListInteraction(), &CFileListInteraction::shiftStateChanged, this, &CMainWindow::setShiftCaptions);
}

void CMainWindow::setShiftCaptions(bool shifted)
{
	for (const auto& caption : _shiftCaptions)
		caption.button->setLabel(shifted ? caption.shifted : caption.normal);
}

bool CMainWindow::shiftKeyHeld()
{
	return (QApplication::keyboardModifiers() & Qt::ShiftModifier) != 0;
}

void CMainWindow::initActions()
{
	connect(ui->actionRefresh, &QAction::triggered, this, &CMainWindow::refresh);
	connect(ui->actionFind, &QAction::triggered, this, &CMainWindow::findFiles);

	connect(ui->actionCopy_paths_to_clipboard, &QAction::triggered, this, [this]() {
		if (_currentFileList)
			_currentFileList->copySelectedItemsPathsToClipboard();
	});

	ui->actionExit->setShortcuts(QKeySequence::Quit); // None on Windows
	connect(ui->actionExit, &QAction::triggered, this, &QWidget::close); // closeEvent() closes the other windows once the exit is confirmed

	connect(ui->actionGo_back, &QAction::triggered, this, [this]{ if (_currentFileList) _controller->navigateBack(_currentFileList->panelPosition()); });
	connect(ui->actionGo_forward, &QAction::triggered, this, [this]{ if (_currentFileList) _controller->navigateForward(_currentFileList->panelPosition()); });
	connect(ui->actionGo_to_root, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->toRoot(); });
	ui->actionGo_to_root->setShortcuts({ ui->actionGo_to_root->shortcut(), QKeySequence{ QSL("Ctrl+\\") } });
	connect(ui->actionGo_to_address_bar, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->focusPathNavigatorWithPathSelected(); });

	// QMenu renders the text after '\t' in the shortcut column instead of the real shortcut - used to also advertise mouse gestures
	ui->actionGo_back->setText(ui->actionGo_back->text() + QSL("\tAlt+Left, Shift+Wheel Up"));
	ui->actionGo_forward->setText(ui->actionGo_forward->text() + QSL("\tAlt+Right, Shift+Wheel Down"));
	ui->actionClose_Tab->setText(ui->actionClose_Tab->text() + QSL("\tCtrl+W, MMB"));

	connect(ui->actionConfigure_programs, &QAction::triggered, this, &CMainWindow::configureUserPrograms);
	_userPrograms = loadUserPrograms();
	rebuildProgramsMenu();

	connect(ui->actionOpen_Console_Here, &QAction::triggered, this, [this] { openTerminalInCurrentFolder(false); });
	connect(ui->actionOpen_Admin_console_here, &QAction::triggered, this, [this] { openTerminalInCurrentFolder(true); });

	ui->action_Show_hidden_files->setChecked(_controller->showHiddenFiles());
#ifndef _WIN32
	ui->action_Show_hidden_files->setShortcut(QKeySequence{ QSL("Alt+H") }); // This is a common shortcut for Linux file managers
#else
	ui->action_Show_hidden_files->setShortcut(QKeySequence{ QSL("Ctrl+Alt+H") }); // Cannot use Alt+H because it's the accelerator for the "Help" item in the main menu
#endif

	connect(ui->action_Show_hidden_files, &QAction::triggered, this, &CMainWindow::showHiddenFiles);

	// For the active panel's tab: the checks are set as the menu opens
	auto* viewModeGroup = new QActionGroup{ ui->menu_View };
	viewModeGroup->addAction(ui->actionBrief_view);
	viewModeGroup->addAction(ui->actionDetails_view);
	viewModeGroup->addAction(ui->actionThumbnail_view);
	connect(ui->actionBrief_view, &QAction::triggered, this, [this] { _currentFileList->setViewMode(FileListViewMode::Brief); });
	connect(ui->actionDetails_view, &QAction::triggered, this, [this] { _currentFileList->setViewMode(FileListViewMode::Details); });
	connect(ui->actionThumbnail_view, &QAction::triggered, this, [this] { _currentFileList->setViewMode(FileListViewMode::Thumbnails); });
#ifdef __APPLE__
	// Cmd+Option+digit: Cmd+digit switches tabs
	ui->actionBrief_view->setShortcut(QKeySequence{ QSL("Ctrl+Alt+1") });
	ui->actionDetails_view->setShortcut(QKeySequence{ QSL("Ctrl+Alt+2") });
	ui->actionThumbnail_view->setShortcut(QKeySequence{ QSL("Ctrl+Alt+3") });
#endif
	connect(ui->menu_View, &QMenu::aboutToShow, this, [this] {
		const FileListViewMode mode = _currentFileList->viewMode();
		ui->actionBrief_view->setChecked(mode == FileListViewMode::Brief);
		ui->actionDetails_view->setChecked(mode == FileListViewMode::Details);
		ui->actionThumbnail_view->setChecked(mode == FileListViewMode::Thumbnails);
		ui->menuThumbnails->menuAction()->setEnabled(mode != FileListViewMode::Brief); // The brief view shows icons only
	});

	auto* thumbnailSizeGroup = new QActionGroup{ ui->menuThumbnails };
	const auto addThumbnailSizeAction = [this, thumbnailSizeGroup](const QString& text, const int size) {
		QAction* action = ui->menuThumbnails->addAction(text, this, [this, size] { _currentFileList->setThumbnailSize(size); });
		action->setCheckable(true);
		action->setData(size);
		thumbnailSizeGroup->addAction(action);
	};
	addThumbnailSizeAction(tr("Off"), 0);
	for (const int size : CPanelWidget::thumbnailSizes)
		addThumbnailSizeAction(tr("%1 px").arg(size), size);

	connect(ui->menuThumbnails, &QMenu::aboutToShow, this, [this, thumbnailSizeGroup] {
		const bool detailsView = _currentFileList->viewMode() == FileListViewMode::Details;
		for (QAction* action : thumbnailSizeGroup->actions())
		{
			action->setChecked(action->data().toInt() == _currentFileList->thumbnailSize());
			if (action->data().toInt() == 0)
				action->setEnabled(detailsView); // The thumbnail view always shows thumbnails
		}
	});
	connect(ui->actionShowAllFiles, &QAction::triggered, this, &CMainWindow::showAllFilesFromCurrentFolderAndBelow);
	connect(ui->actionGoToFileLocation, &QAction::triggered, this, [this] {
		if (_currentFileList)
			_controller->goToItem(_currentFileList->panelPosition(), _controller->panel(_currentFileList->panelPosition()).currentItem());
	});
	connect(ui->action_Settings, &QAction::triggered, this, &CMainWindow::openSettingsDialog);
	connect(ui->actionCalculate_occupied_space, &QAction::triggered, this, &CMainWindow::calculateStatistics);
	connect(ui->actionCalculate_each_folder_s_size, &QAction::triggered, this, &CMainWindow::calculateEachFolderSize);
	connect(ui->actionCompare_files, &QAction::triggered, this, &CMainWindow::compareFiles);
	connect(ui->actionCompare_folders, &QAction::triggered, this, &CMainWindow::compareFolders);
	connect(ui->actionFind_duplicate_files, &QAction::triggered, this, &CMainWindow::findDuplicateFiles);
	connect(ui->actionBatch_rename, &QAction::triggered, this, &CMainWindow::batchRename);
	connect(ui->actionJump_to_first_file, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->moveCursorToFirstFile(); });
	connect(ui->actionQuick_view, &QAction::triggered, this, &CMainWindow::toggleQuickView);
#ifdef __APPLE__
	ui->actionQuick_view->setShortcut(QKeySequence{ QSL("Ctrl+Alt+Q") }); // Cmd+Option+Q: macOS takes Cmd+Shift+Q for Log Out
#endif
	connect(ui->actionFilter_items, &QAction::triggered, this, &CMainWindow::filterItemsByName);
	connect(ui->actionSort_by_name, &QAction::triggered, this, [this] { _currentFileList->sortBy(FileListSortField::Name); });
	connect(ui->actionSort_by_extension, &QAction::triggered, this, [this] { _currentFileList->sortBy(FileListSortField::Extension); });
	connect(ui->actionSort_by_date, &QAction::triggered, this, [this] { _currentFileList->sortBy(FileListSortField::Date); });
	connect(ui->actionSort_by_size, &QAction::triggered, this, [this] { _currentFileList->sortBy(FileListSortField::Size); });
#ifdef __APPLE__
	// Option, not Cmd: Cmd+F5 toggles VoiceOver
	ui->actionSort_by_name->setShortcut(QKeySequence{ QSL("Alt+F3") });
	ui->actionSort_by_extension->setShortcut(QKeySequence{ QSL("Alt+F4") });
	ui->actionSort_by_date->setShortcut(QKeySequence{ QSL("Alt+F5") });
	ui->actionSort_by_size->setShortcut(QKeySequence{ QSL("Alt+F6") });
#endif

	connect(ui->action_Invert_selection, &QAction::triggered, this, &CMainWindow::invertSelection);
	connect(ui->action_Select_by_pattern, &QAction::triggered, this, [this] { selectItemsByPattern(true); });
	connect(ui->action_Deselect_by_pattern, &QAction::triggered, this, [this] { selectItemsByPattern(false); });
	connect(ui->action_Select_by_extension, &QAction::triggered, this, [this] { if (_currentFileList) _currentFileList->selectFilesWithExtensionOfCurrentItem(); });

	connect(ui->actionFull_screen_mode, &QAction::toggled, this, &CMainWindow::toggleFullScreenMode);
	connect(ui->actionTablet_mode, &QAction::toggled, this, &CMainWindow::toggleTabletMode);

	connect(ui->action_Check_for_updates, &QAction::triggered, this, &CMainWindow::checkForUpdates);
	AppImageDesktopEntry::addToggleAction(*ui->menu_Help, this, ui->actionInstall_fcterm_command);
#ifdef _WIN32
	ui->actionInstall_fcterm_command->setVisible(false); // The command is a symbolic link: Linux and macOS only
#else
	connect(ui->actionInstall_fcterm_command, &QAction::triggered, this, [this] { showUserMessage(this, installTerminalCommand()); });
#endif
	connect(ui->action_Report_a_bug, &QAction::triggered, this, &CMainWindow::reportBug);
	connect(ui->actionAbout, &QAction::triggered, this, &CMainWindow::about);

	// Tabs menu. Actions route to the active panel's widget.
	connect(ui->actionNew_Tab, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->createNewTab(); });
	connect(ui->actionClose_Tab, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->closeCurrentTab(); });
	connect(ui->actionReopen_Closed_Tab, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->reopenLastClosedTab(); });
	connect(ui->actionDuplicate_Tab, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->duplicateCurrentTab(); });
	connect(ui->actionDuplicate_Tab_on_Other_Side, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->duplicateCurrentTabOnOtherSide(); });
	connect(ui->actionClose_All_Other_Tabs, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->closeAllTabsExceptCurrent(); });
	connect(ui->actionNext_Tab, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->switchTabBy(+1); });
	connect(ui->actionPrevious_Tab, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->switchTabBy(-1); });
	connect(ui->actionOpen_Folder_Under_Cursor_in_New_Tab, &QAction::triggered, this, [this]{ if (_currentFileList) _currentFileList->openCurrentItemInNewTab(); });
}

// Not along the focus chain: it holds other stops, such as the scroll buttons of a tab bar whose tabs do not fit
bool CMainWindow::fileListTabNavigation()
{
	assert_and_return_r(_otherFileList, false);
	if (otherPanelDisplayController().quickView().isOpen())
		return false;

	_otherFileList->setFocusToFileList();
	return true;
}

[[nodiscard]] static QStringList absolutePathsOf(const std::vector<CEntryPath>& entries)
{
	QStringList paths;
	paths.reserve(static_cast<qsizetype>(entries.size()));
	for (const CEntryPath& entry : entries)
		paths.push_back(entry.value());
	return paths;
}

bool CMainWindow::launchFileTransfer(TransferKind kind, const QStringList& sourcePaths, const QString& destinationDirectory,
	const TransferPrompt promptPolicy, std::function<void(const OperationSummary&)> onCompletion)
{
	if (sourcePaths.empty() || destinationDirectory.isEmpty())
		return false;

	// Raised before the prompt: a drop from another application leaves this window in the background (#91)
	raise();
	activateWindow();

	const QString prefill = prefillTransferDestination(kind, sourcePaths, destinationDirectory);
	const QString caption = kind == TransferKind::Copy ? tr("Copy files") : tr("Move files");
	const QString label = (kind == TransferKind::Copy ? tr("Copy %1 %2 to") : tr("Move %1 %2 to"))
		.arg(sourcePaths.size()).arg(sourcePaths.size() > 1 ? tr("files") : tr("file"));

	CFileOperationConfirmationPrompt prompt(caption, label, toNativeSeparators(prefill), kind == TransferKind::Copy, this);
	if (transferPromptShown(promptPolicy))
	{
		if (prompt.exec() != QDialog::Accepted)
			return false;
	}

	auto request = makeUiTransferRequest(kind, sourcePaths, prompt.text(), destinationDirectory, prompt.linkMode());
	if (!request)
	{
		QMessageBox::warning(this, tr("Operation cannot start"), requestValidationErrorText(request.error()));
		return false;
	}

	if (kind == TransferKind::Move)
		releaseFilesWithin(absolutePathsOf(request->sources));

	auto* dialog = new CFileOperationDialog(std::move(*request), [this](QSize dialogFrameSize) { return nextBackgroundDialogPosition(dialogFrameSize); }, this);
	dialog->setCompletionHandler([this, onCompletion = std::move(onCompletion)](const OperationSummary& summary) {
		_controller->refreshUnwatchedViews();
		if (onCompletion)
			onCompletion(summary);
	});
	registerFileOperationDialog(dialog);
	dialog->start(); // Shows itself once the operation proves long enough to be worth a window
	return true;
}

void CMainWindow::releaseFilesWithin(const QStringList& paths)
{
	const auto affected = [&paths](const QString& filePath) {
		// A folder's path may lack the trailing separator
		return std::any_of(paths.cbegin(), paths.cend(), [&filePath](const QString& path) {
			if (!filePath.startsWith(path))
				return false;

			return filePath.size() == path.size() || path.endsWith('/') || filePath[path.size()] == '/';
		});
	};

	const auto releaseViewedFile = [&affected](const CViewerPage& page) {
		if (page.isOpen() && affected(page.filePath()))
			page.viewer()->closeFile();
	};

	// Quick view stays on its side when the active panel switches, so either side may host it
	releaseViewedFile(_leftPanelDisplayController.quickView());
	releaseViewedFile(_rightPanelDisplayController.quickView());

	for (QMainWindow* window : _toolWindows)
	{
		if (auto* viewerWindow = dynamic_cast<CViewerWindow*>(window); viewerWindow && affected(viewerWindow->filePath()))
			viewerWindow->viewer().closeFile();
		else if (auto* editorWindow = dynamic_cast<TextEditorWindow*>(window); editorWindow && affected(editorWindow->editor().filePath()))
			editorWindow->editor().stopWatchingFile();
		else if (auto* duplicatesWindow = dynamic_cast<CDuplicateFilesWindow*>(window))
			releaseViewedFile(duplicatesWindow->preview());
	}
}

QPoint CMainWindow::nextBackgroundDialogPosition(const QSize dialogFrameSize) const
{
	const QRect availableArea = screen()->availableGeometry();
	const int areaRight = availableArea.x() + availableArea.width();
	const int areaBottom = availableArea.y() + availableArea.height();

	// A row is a band of this dialog's own height, so a taller neighbour straddling two bands blocks both.
	for (int rowTop = availableArea.y(); rowTop + dialogFrameSize.height() <= areaBottom; rowTop += dialogFrameSize.height())
	{
		const QRect row{ availableArea.x(), rowTop, availableArea.width(), dialogFrameSize.height() };

		int x = availableArea.x();
		for (const CFileOperationDialog* dialog : _activeFileOperationDialogs)
		{
			if (!dialog->isInBackgroundMode())
				continue;

			const QRect frame = dialog->frameGeometry();
			if (frame.intersects(row))
				x = std::max(x, frame.x() + frame.width());
		}

		if (x + dialogFrameSize.width() <= areaRight)
			return { x, rowTop };
	}

	return availableArea.topLeft(); // Every row is full: stack over the oldest
}

void CMainWindow::closeEvent(QCloseEvent *e)
{
	// Before the other top-level windows close: a cancelled exit must leave them open.
	// The windows that may refuse close first, one at a time, and those closed before a refusal stay closed:
	//   editors - each asks about its unsaved changes;
	//   a visible operation dialog - asks whether to cancel its running operation. A hidden one is not shown yet, or already cancelled.
	// Iterates copies: close() deletes a window, and with it its entry in these lists, at a time Qt does not document.
	for (QMainWindow* window : std::vector{ _toolWindows })
	{
		if (auto* editorWindow = dynamic_cast<TextEditorWindow*>(window); editorWindow && !editorWindow->close())
		{
			e->ignore();
			return;
		}
	}

	for (CFileOperationDialog* dialog : std::vector{ _activeFileOperationDialogs })
	{
		if (dialog->isVisible() && !dialog->close())
		{
			e->ignore();
			return;
		}
	}

	if (!terminateRunningCommandsForExit())
	{
		e->ignore();
		return;
	}

	// Every tab's sort and columns; the panels own that store.
	ui->leftPanel->saveTabViewStates();
	ui->rightPanel->saveTabViewStates();

	// Close all other top-level windows (incl. the plugins), otherwise the app won't exit.
	for (QWindow* w : QApplication::topLevelWindows())
	{
		if (w)
			w->close();
	}

	QMainWindow::closeEvent(e);
}

bool CMainWindow::terminateRunningCommandsForExit()
{
	const QStringList runningCommands = ui->commandOutputArea->runningCommands();
	if (runningCommands.empty())
		return true;

	const auto choice = MessageDialog::question(this, tr("Commands still running"),
		tr("Exiting terminates these commands and every program they started."),
		{ tr("Terminate") }, 0, true, QMessageBox::Warning, runningCommands.join('\n'));
	if (!choice)
		return false;

	ui->commandOutputArea->terminateRunningCommands();
	return true;
}

void CMainWindow::changeEvent(QEvent *e)
{
	if (e->type() == QEvent::ThemeChange)
		_iconProvider.invalidateCache();

	QMainWindow::changeEvent(e);
}

#ifdef _WIN32

// Reloads the icon named by a SHCNE_UPDATEIMAGE into this process's system image lists: the shell caches icons by
// location, so an icon file overwritten in place keeps its old bitmap until then.
// False when nothing was replaced, e.g. when this process has not loaded that icon.
static bool reloadUpdatedShellIcon(const PCIDLIST_ABSOLUTE updateImageItem)
{
	const int imageIndex = ::SHHandleUpdateImage(updateImageItem);
	if (imageIndex < 0)
		return false;

	// SHHandleUpdateImage has accepted the item as this struct.
	const auto* update = reinterpret_cast<const SHChangeUpdateImageIDList*>(updateImageItem);
	bool replaced = false;
	// The lists CIconProviderImpl reads. An image has the same index in each.
	for (const int list : { SHIL_SMALL, SHIL_EXTRALARGE, SHIL_JUMBO })
	{
		Microsoft::WRL::ComPtr<IImageList> imageList;
		int iconSize = 0, iconHeight = 0;
		const bool listRead = SUCCEEDED(::SHGetImageList(list, IID_PPV_ARGS(&imageList))) && SUCCEEDED(imageList->GetIconSize(&iconSize, &iconHeight));
		assert_r(listRead);
		if (!listRead)
			continue;

		HICON icon = nullptr;
		// Fails on a location that is not a file, or no longer exists.
		if (FAILED(::SHDefExtractIconW(update->szName, update->iIconIndex, update->uFlags, &icon, nullptr, static_cast<UINT>(iconSize))) || !icon)
			return replaced;

		int replacedIndex = -1;
		replaced |= SUCCEEDED(imageList->ReplaceIcon(imageIndex, icon, &replacedIndex));
		::DestroyIcon(icon);
	}
	return replaced;
}

static void handleShellChangeNotification(CIconProvider& iconProvider, const WPARAM wParam, const LPARAM lParam)
{
	PIDLIST_ABSOLUTE* pidls = nullptr;
	LONG event = 0;
	const HANDLE lock = ::SHChangeNotification_Lock(reinterpret_cast<HANDLE>(wParam), static_cast<DWORD>(lParam), &pidls, &event);
	assert_and_return_r(lock, );

	if (event == SHCNE_ASSOCCHANGED)
		iconProvider.invalidateCache();
	else if (event == SHCNE_UPDATEIMAGE)
	{
		// The second PIDL carries the icon's location, the first is a placeholder
		if (pidls && pidls[1] && reloadUpdatedShellIcon(pidls[1]))
			iconProvider.invalidateCache();
	}
	else if (pidls && pidls[0]) // The first PIDL is the item; the remaining registered events leave the second empty
	{
		constexpr DWORD pathCapacity = 32768;
		WCHAR path[pathCapacity];
		if (::SHGetPathFromIDListEx(pidls[0], path, pathCapacity, GPFIDL_DEFAULT))
			iconProvider.markIconStale(toPosixSeparators(QString::fromWCharArray(path)));
	}

	::SHChangeNotification_Unlock(lock);
}

void CMainWindow::showEvent(QShowEvent *e)
{
	QMainWindow::showEvent(e);

	if (_shellNotificationId != 0)
		return;

	// Null pidl with fRecursive: the whole namespace. An item update can concern any cached path.
	SHChangeNotifyEntry entry{};
	entry.fRecursive = TRUE;

	// UPDATEITEM is what overlay handlers send; UPDATEDIR and ATTRIBUTES cover a folder's own icon and attribute-driven overlays.
	// UPDATEIMAGE is what SHUpdateImage sends for an icon file overwritten in place, e.g. by an installer.
	constexpr LONG events = SHCNE_ASSOCCHANGED | SHCNE_UPDATEITEM | SHCNE_UPDATEDIR | SHCNE_ATTRIBUTES | SHCNE_UPDATEIMAGE;
	// SHCNRF_NewDelivery: the PIDLs arrive in shared memory, mapped by SHChangeNotification_Lock. Without it they are
	// pointers into the sender's process.
	_shellNotificationId = ::SHChangeNotifyRegister(reinterpret_cast<HWND>(winId()), SHCNRF_ShellLevel | SHCNRF_NewDelivery, events, ShellChangeNotificationMessage, 1, &entry);
	assert_r(_shellNotificationId != 0);
}

static void refreshPanelsOnRemovedDrives(CController& controller, const LPARAM lParam)
{
	const auto* const header = reinterpret_cast<const DEV_BROADCAST_HDR*>(lParam);
	if (header == nullptr || header->dbch_devicetype != DBT_DEVTYP_VOLUME)
		return;

	const DWORD removedDrives = reinterpret_cast<const DEV_BROADCAST_VOLUME*>(header)->dbcv_unitmask; // Bit 0 is A:
	for (int drive = 0; drive < 26; ++drive)
	{
		if ((removedDrives & (1u << drive)) != 0)
			controller.refreshPanelsOnRemovedDrive(QChar{ 'A' + drive });
	}
}

bool CMainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
	const MSG* msg = static_cast<const MSG*>(message);
	if (msg->message == ShellChangeNotificationMessage)
		handleShellChangeNotification(_iconProvider, msg->wParam, msg->lParam);
	else if (msg->message == WM_DEVICECHANGE && msg->wParam == DBT_DEVICEREMOVECOMPLETE)
		refreshPanelsOnRemovedDrives(*_controller, msg->lParam);

	return QMainWindow::nativeEvent(eventType, message, result);
}

#endif

bool CMainWindow::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == ui->_commandLine && event->type() == QEvent::KeyPress)
	{
		auto* keyEvent = static_cast<QKeyEvent*>(event);
		if (keyEvent->key() == Qt::Key_Escape)
			clearCommandLineAndRestoreFocus();
	}

	return QMainWindow::eventFilter(watched, event);
}

void CMainWindow::itemActivated(qulonglong hash, CPanelWidget *panel)
{
	auto result = _controller->itemActivated(hash, panel->panelPosition());
	if (result.isProgram)
	{
		if (auto launched = OsShell::runExecutable(result.pathToLaunch, QString(), QFileInfo(result.pathToLaunch).absolutePath()); !launched)
			result = { FileOperationResultCode::Fail, std::move(launched.error()) };
	}
	else if (!result.pathToLaunch.isEmpty())
	{
#ifdef _WIN32
		if (auto opened = OsShell::openWithDefaultApplication(result.pathToLaunch, reinterpret_cast<void*>(winId())); !opened)
			result = { FileOperationResultCode::Fail, std::move(opened.error()) };
#else
		if (!QDesktopServices::openUrl(QUrl::fromLocalFile(result.pathToLaunch)))
			result.code = FileOperationResultCode::Fail; // Without a reason: QDesktopServices reports none
#endif
	}

	switch (result.code)
	{
	case FileOperationResultCode::ObjectDoesntExist:
		QMessageBox(QMessageBox::Warning, tr("Error"), tr("The file doesn't exist.")).exec();
		break;
	case FileOperationResultCode::Fail:
		showLaunchError(this, tr("Failed to launch %1").arg(toNativeSeparators(_controller->itemByHash(panel->panelPosition(), hash).fullAbsolutePath())), result.errorText);
		break;
	case FileOperationResultCode::DirNotAccessible:
		QMessageBox(QMessageBox::Critical, tr("No access"), tr("This item is not accessible.")).exec();
		break;
	default:
		break;
	}
}

void CMainWindow::currentPanelChanged(const Panel panel)
{
	if (panel == Panel::RightPanel)
	{
		_currentFileList = _rightPanelDisplayController.panelWidget();
		_otherFileList = _leftPanelDisplayController.panelWidget();
	}
	else if (panel == Panel::LeftPanel)
	{
		_currentFileList = _leftPanelDisplayController.panelWidget();
		_otherFileList = _rightPanelDisplayController.panelWidget();
	}
	else
		assert_unconditional_r("Invalid \'panel\' argument");

	if (_currentFileList)
		_currentFileList->setShownAsActivePanel(true);
	if (_otherFileList)
		_otherFileList->setShownAsActivePanel(false);

	if (!_currentFileList)
	{
		_commandLineCompleter.setModel(nullptr);
		return;
	}

	_controller->activePanelChanged(_currentFileList->panelPosition());
	QSettings().setValue(KEY_LAST_ACTIVE_PANEL, (int)_currentFileList->panelPosition());
	ui->fullPath->setText(_controller->panel(_currentFileList->panelPosition()).currentDirPathNative());
	_commandLineCompleter.setModel(_currentFileList->model());
}

void CMainWindow::uiThreadTimerTick()
{
	if (_controller)
		_controller->uiThreadTimerTick();

	_iconProvider.uiThreadTimerTick();
	_thumbnailProvider.uiThreadTimerTick();
}

void CMainWindow::drainUiQueuesSoon()
{
	QMetaObject::invokeMethod(this, [this] { uiThreadTimerTick(); }, Qt::QueuedConnection);
}

// Window title management (#143)
void CMainWindow::updateWindowTitleWithCurrentFolderNames()
{
	QString leftPanelDirName = _controller->panel(Panel::LeftPanel).currentDirName();
	if (leftPanelDirName.length() > 1 && leftPanelDirName.endsWith('/'))
		leftPanelDirName.chop(1);

	QString rightPanelDirName = _controller->panel(Panel::RightPanel).currentDirName();
	if (rightPanelDirName.length() > 1 && rightPanelDirName.endsWith('/'))
		rightPanelDirName.chop(1);

	setWindowTitle('[' % leftPanelDirName % "] / [" % rightPanelDirName % ']');
}

void CMainWindow::splitterContextMenuRequested(QPoint pos)
{
	const QPoint globalPos = dynamic_cast<QWidget*>(sender())->mapToGlobal(pos);
	QMenu menu;
	menu.addAction(QSL("50%"));
	QAction * selectedItem = menu.exec(globalPos);
	if (selectedItem)
	{
		const int width = (ui->leftPanel->width() + ui->rightPanel->width()) / 2;
		QList<int> sizes;
		sizes.push_back(width);
		sizes.push_back(width);

		ui->splitter->setSizes(sizes);
	}
}

[[nodiscard]] static QStringList absolutePathsOf(const std::vector<CFileSystemObject>& items)
{
	QStringList paths;
	paths.reserve(static_cast<qsizetype>(items.size()));
	for (const CFileSystemObject& item : items)
		paths.push_back(item.fullAbsolutePath());
	return paths;
}

void CMainWindow::copySelectedFiles(const TransferPrompt promptPolicy)
{
	if (!_currentFileList || !_otherFileList)
		return;

	const Panel p = _currentFileList->panelPosition();
	const std::vector<CFileSystemObject> sources = _controller->panel(p).selectedItemsOrCurrentItem();
	std::vector<qulonglong> sourceHashes;
	sourceHashes.reserve(sources.size());
	for (const CFileSystemObject& source : sources)
		sourceHashes.push_back(source.hash());

	// Only a copy deselects explicitly: a move or a deletion removes its sources, which deselects them
	launchFileTransfer(TransferKind::Copy, absolutePathsOf(sources), _otherFileList->currentDirPathNative(), promptPolicy,
		[this, p, tabId = _controller->activeTabId(p), sourceHashes = std::move(sourceHashes)](const OperationSummary& summary) {
			_controller->deselectCopiedItems(p, tabId, sourceHashes, summary);
			(p == Panel::LeftPanel ? ui->leftPanel : ui->rightPanel)->applyCoreSelection();
		});
}

void CMainWindow::moveSelectedFiles(const TransferPrompt promptPolicy)
{
	if (_currentFileList && _otherFileList)
		launchFileTransfer(TransferKind::Move, absolutePathsOf(_controller->panel(_currentFileList->panelPosition()).selectedItemsOrCurrentItem()), _otherFileList->currentDirPathNative(), promptPolicy);
}

#ifdef _WIN32
[[nodiscard]] static std::vector<std::wstring> nativePathsOf(const QStringList& paths)
{
	std::vector<std::wstring> nativePaths;
	nativePaths.reserve(static_cast<size_t>(paths.size()));
	for (const QString& path : paths)
		nativePaths.emplace_back(toNativeSeparators(path).toStdWString());
	return nativePaths;
}
#else
// The items, and a line with the reason for each
[[nodiscard]] static std::pair<QStringList, QString> pathsAndDetailsOf(const std::vector<OsShell::TrashFailure>& failures)
{
	QStringList paths, details;
	for (const OsShell::TrashFailure& failure : failures)
	{
		paths.push_back(failure.path);
		details.push_back(failure.path % QStringLiteral(": ") % failure.reason);
	}
	return { paths, details.join('\n') };
}
#endif

void CMainWindow::deleteFiles()
{
	performDeletion(true);
}

void CMainWindow::deleteFilesIrrevocably()
{
	performDeletion(false);
}

void CMainWindow::performDeletion(const bool toTrash)
{
	if (!_currentFileList)
		return;

	QStringList sourcePaths = absolutePathsOf(withoutItemsCoveredByOthers(_controller->panel(_currentFileList->panelPosition()).selectedItemsOrCurrentItem(), FolderLinks::NotFollowed));
	if (sourcePaths.empty())
		return;

	const DeletionBackend backend = deletionBackendFor(toTrash, DesktopShellUse::Allowed);
	if (backend == DeletionBackend::InternalJob)
	{
		if (QMessageBox::question(this, tr("Are you sure?"), tr("Do you want to delete the selected files and folders completely?"), QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes)
			startPermanentDeletion(sourcePaths);
		return;
	}

	// Precedes the shell's confirmation, where there is one: that runs on a worker thread
	releaseFilesWithin(sourcePaths);

#ifdef _WIN32
	auto* windowHandle = WidgetUtils::nativeOwnerWinId(this);
	const bool moveToTrash = backend == DeletionBackend::NativeShellTrash;
	_shellOperations.run([this, paths = nativePathsOf(sourcePaths), moveToTrash, windowHandle]() {
		if (!OsShell::deleteItems(paths, moveToTrash, windowHandle))
			QMetaObject::invokeMethod(this, showDeleteItemsError, Qt::QueuedConnection);
		QMetaObject::invokeMethod(this, [this] { _controller->refreshUnwatchedViews(); }, Qt::QueuedConnection);
	});
#else
	_controller->moveToTrash(std::move(sourcePaths), backend, [this](const std::vector<OsShell::TrashFailure>& failures) {
		if (!failures.empty())
			offerPermanentDeletion(failures);
	});
#endif
}

void CMainWindow::moveFilesToTrash(QStringList paths, std::function<void(const QStringList& remainingPaths)> onFinished)
{
	assert_and_return_r(!_movingFilesToTrash, );
	_movingFilesToTrash = true;
	releaseFilesWithin(paths);

#ifdef _WIN32
	auto* windowHandle = WidgetUtils::nativeOwnerWinId(this);
	_shellOperations.run([this, paths = std::move(paths), windowHandle, onFinished = std::move(onFinished)] {
		if (!OsShell::moveItemsToTrash(nativePathsOf(paths), windowHandle))
			QMetaObject::invokeMethod(this, showDeleteItemsError, Qt::QueuedConnection);

		QStringList remainingPaths;
		for (const QString& path : paths)
		{
			// Any other error, such as a disconnected drive, does not tell that the file is gone
			const auto status = thin_io::get_entry_status(thin_io::native_path(path).data(), thin_io::link_behavior::do_not_follow);
			if (status || status.error().native_code != ERROR_FILE_NOT_FOUND)
				remainingPaths.push_back(path);
		}

		QMetaObject::invokeMethod(this, [this, onFinished, remainingPaths] {
			_movingFilesToTrash = false;
			_controller->refreshUnwatchedViews();
			onFinished(remainingPaths);
		}, Qt::QueuedConnection);
	});
#else
	_controller->moveToTrash(std::move(paths), deletionBackendFor(true, DesktopShellUse::Allowed),
		[this, onFinished = std::move(onFinished)](const std::vector<OsShell::TrashFailure>& failures) {
			_movingFilesToTrash = false;
			const auto [remainingPaths, details] = pathsAndDetailsOf(failures);
			onFinished(remainingPaths);
			if (!failures.empty())
				MessageDialog::notice(this, tr("Cannot move to trash"), tr("Files that could not be moved to the trash: %1.").arg(failures.size()), details);
		});
#endif
}

void CMainWindow::startPermanentDeletion(const QStringList& paths)
{
	auto request = makePermanentDeleteRequest(paths);
	if (!request)
	{
		QMessageBox::warning(this, tr("Operation cannot start"), requestValidationErrorText(request.error()));
		return;
	}

	releaseFilesWithin(absolutePathsOf(request->sources));

	auto* dialog = new CFileOperationDialog(std::move(*request), [this](QSize dialogFrameSize) { return nextBackgroundDialogPosition(dialogFrameSize); }, this);
	dialog->setCompletionHandler([this](const OperationSummary&) { _controller->refreshUnwatchedViews(); });
	registerFileOperationDialog(dialog);
	dialog->start(); // Shows itself once the operation proves long enough to be worth a window
}

#ifndef _WIN32
void CMainWindow::offerPermanentDeletion(const std::vector<OsShell::TrashFailure>& failures)
{
	const auto [failedPaths, details] = pathsAndDetailsOf(failures);
	const QString text = failures.size() == 1
		? tr("This item could not be moved to the trash. Delete it permanently?")
		: tr("%1 items could not be moved to the trash. Delete them permanently?").arg(failures.size());
	if (MessageDialog::question(this, tr("Cannot move to trash"), text, { tr("Delete permanently") }, 0, true, QMessageBox::Warning, details))
		startPermanentDeletion(failedPaths);
}
#endif

void CMainWindow::createFolder()
{
	if (!_currentFileList)
		return;

	const auto currentItem = _currentFileList->currentItemHash() != 0 ? _controller->itemByHash(_currentFileList->panelPosition(), _currentFileList->currentItemHash()) : CFileSystemObject();
	const QString currentItemName = !currentItem.isCdUp() ? currentItem.fullName().toString() : QString();

	QInputDialog dialog(this);
	dialog.setWindowIcon(QFileIconProvider().icon(QFileIconProvider::Folder));
	dialog.setWindowTitle(tr("New folder"));
	dialog.setLabelText(tr("Enter the name for the new directory"));
	dialog.setTextValue(currentItemName);

	const QString dirName = dialog.exec() == QDialog::Accepted ? dialog.textValue() : QString();
	if (dirName.isEmpty())
		return;

	if (const auto message = _controller->createFolder(_currentFileList->panelPosition(), dirName))
		showUserMessage(this, *message);
}

void CMainWindow::createFile()
{
	if (!_currentFileList)
		return;

	const auto currentItem = _currentFileList->currentItemHash() != 0 ? _controller->itemByHash(_currentFileList->panelPosition(), _currentFileList->currentItemHash()) : CFileSystemObject();
	const QString currentItemName = !currentItem.isCdUp() ? currentItem.fullName().toString() : QString();

	QInputDialog dialog(this);
	dialog.setWindowIcon(QFileIconProvider().icon(QFileIconProvider::File));
	dialog.setWindowTitle(tr("New file"));
	dialog.setLabelText(tr("Enter the name for the new file"));
	dialog.setTextValue(currentItemName);

	const QString fileName = dialog.exec() == QDialog::Accepted ? dialog.textValue() : QString();
	if (fileName.isEmpty())
		return;

	if (const auto message = _controller->createFile(_currentFileList->panelPosition(), fileName))
		showUserMessage(this, *message);
}

void CMainWindow::invertSelection()
{
	if (_currentFileList)
		_currentFileList->invertSelection();
}

void CMainWindow::selectItemsByPattern(const bool selected)
{
	if (!_currentFileList)
		return;

	QDialog dialog{ this };
	dialog.setWindowTitle(selected ? tr("Select by pattern") : tr("Deselect by pattern"));
	auto* pattern = new QLineEdit{ QStringLiteral("*") };
	pattern->selectAll();
	auto* filesOnly = new QCheckBox{ tr("&Files only") };
	auto* buttons = new QDialogButtonBox{ QDialogButtonBox::Ok | QDialogButtonBox::Cancel };
	buttons->button(QDialogButtonBox::Ok)->setText(selected ? tr("Select") : tr("Deselect"));
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

	auto* layout = new QVBoxLayout{ &dialog };
	layout->addWidget(new QLabel{ tr("Names matching (separate patterns with ;)") });
	layout->addWidget(pattern);
	layout->addWidget(filesOnly);
	layout->addWidget(buttons);

	if (dialog.exec() == QDialog::Accepted)
		_currentFileList->setItemsSelectedByPattern(pattern->text(), selected, filesOnly->isChecked());
}

// Other UI commands
void CMainWindow::viewFile()
{
	openViewerWindow({});
}

void CMainWindow::viewFileInTextViewer()
{
	openViewerWindow(ViewerCategory::Text);
}

void CMainWindow::editFile()
{
	if (QSettings{}.value(KEY_EDITOR_USE_EXTERNAL).toBool())
		editFileInExternalEditor();
	else
		editFileInBuiltInEditor();
}

void CMainWindow::editFileInBuiltInEditor()
{
	const QString path = currentItemPath();
	if (!CFileSystemObject{ path }.isFile())
		return;

	TextEditorWindow::openFile(path, this, {
		.settingsRootKey = KEY_EDITOR_SETTINGS_ROOT,
		.initialize = [this](TextEditorWindow& window) {
			trackToolWindow(&window);
			window.setWindowIcon(window.editor().windowIcon());
		}
	});
}

void CMainWindow::editFileInExternalEditor()
{
#ifdef _WIN32
	const QString defaultEditor = "notepad.exe";
#else
	const QString defaultEditor;
#endif

	QString editorPath = QSettings().value(KEY_EDITOR_PATH, defaultEditor).toString();
	if (FileSystemHelpers::resolvePath(editorPath).isEmpty())
	{
		if (QMessageBox::question(this, tr("Editor not configured"), tr("No editor program has been configured (or the specified path doesn't exist). Do you want to specify the editor now?")) == QMessageBox::Yes)
		{
#ifdef _WIN32
			const QString mask(tr("Executable files (*.exe *.cmd *.bat)"));
#else
			const QString mask;
#endif
			editorPath = QFileDialog::getOpenFileName(this, tr("Browse for editor program"), QString(), mask);
			if (editorPath.isEmpty())
				return;

			QSettings().setValue(KEY_EDITOR_PATH, editorPath);
		}
		else
			return;
	}

	const QString currentFile = currentItemPath();
	if (!currentFile.isEmpty())
	{
#ifdef __APPLE__
		QString program = QSettings().value(KEY_EDITOR_PATH).toString();
		bool started = false;
		if (program.endsWith(".app"))
			started = QProcess::startDetached("open", QStringList{"-a", program, currentFile});
		else
			started = QProcess::startDetached(program, QStringList{currentFile});
#else
		const bool started = QProcess::startDetached(editorPath, {currentFile});
#endif

		if (!started)
			QMessageBox::information(this, tr("Error"), tr("Cannot launch %1").arg(editorPath));
	}
}

void CMainWindow::openTerminalInCurrentFolder(bool admin)
{
	if (const auto opened = OsShell::openTerminal(_currentFileList->currentDirPathNative(), admin); !opened)
		showLaunchError(this, tr("Failed to open a terminal"), opened.error());
}

void CMainWindow::showTrashContextMenu()
{
#ifdef _WIN32
	OsShell::recycleBinContextMenu(WidgetUtils::nativeOwnerWinId(this));
#elif defined __linux__ || defined __FreeBSD__
	QStringList volumeRoots;
	for (const VolumeInfo& volume : _controller->volumes())
		volumeRoots.push_back(volume.rootObjectInfo.fullAbsolutePath());
	const OsShell::TrashContents contents = OsShell::trashContents(OsShell::trashFolders(volumeRoots));

	QMenu menu{ this };
	QAction* emptyTrash = menu.addAction(tr("Empty Trash"), [&] {
		const QString question = contents.items.size() == 1
			? tr("Permanently delete the item in the trash?")
			: tr("Permanently delete the %1 items in the trash?").arg(contents.items.size());
		if (QMessageBox::question(this, tr("Empty Trash"), question, QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes)
			startPermanentDeletion(contents.items + contents.records);
	});
	emptyTrash->setEnabled(!contents.items.isEmpty());
	menu.exec(QCursor::pos());
#endif
}

void CMainWindow::toggleQuickView()
{
	if (!otherPanelDisplayController().quickView().isOpen())
		quickViewCurrentFile();
	else
		otherPanelDisplayController().quickView().close();
}

void CMainWindow::duplicateTabOnOtherSide(const CPanelWidget& source, const int tabIndex)
{
	CPanelDisplayController& destination = source.panelPosition() == Panel::LeftPanel ? _rightPanelDisplayController : _leftPanelDisplayController;
	destination.quickView().close();
	destination.panelWidget()->openCopyOfTab(source, tabIndex, /*activate=*/true);
	destination.panelWidget()->setFocusToFileList();
}

void CMainWindow::filterItemsByName()
{
	if (auto* panel = currentPanelDisplayController().panelWidget(); panel)
		panel->showFilterEditor();
}

void CMainWindow::currentItemChanged(Panel p, qulonglong /*itemHash*/)
{
	// The quick view shows the current panel's item
	if (_currentFileList && p == _currentFileList->panelPosition() && otherPanelDisplayController().quickView().isOpen())
		quickViewCurrentFile();
}

void CMainWindow::toggleFullScreenMode(bool fullscreen)
{
	if (fullscreen)
	{
		_windowStateBeforeFullscreen = (windowState() & Qt::WindowMaximized) ? MaximizedWindow : NormalWindow;
		showFullScreen();
	}
	else
	{
		if (_windowStateBeforeFullscreen == MaximizedWindow)
			showMaximized();
		else
			showNormal();
	}
}

void CMainWindow::toggleTabletMode(bool tabletMode)
{
	ui->actionFull_screen_mode->toggle();

	setTabletMode(tabletMode);
	ui->leftPanel->setFileListFontFromSettings();
	ui->rightPanel->setFileListFontFromSettings();
}

bool CMainWindow::executeCommand(const QString& commandLineText)
{
	if (!_currentFileList || commandLineText.isEmpty())
		return false;

	ui->_commandLine->addToHistory(commandLineText);
	runCommandLine(commandLineText, _currentFileList->currentDirPathNative());
	clearCommandLineAndRestoreFocus();

	return true;
}

void CMainWindow::runCommandLine(const QString& commandLine, const QString& workingDir)
{
	// A GUI program run through the shell would hold a pane open for its whole life; a failed check falls back to the shell
	if (const auto guiProgram = OsShell::guiProgramInvocation(commandLine, workingDir))
		launchProgram(this, *guiProgram);
	else
		ui->commandOutputArea->run(commandLine, workingDir);
}

void CMainWindow::selectPreviousCommandInTheCommandLine()
{
	ui->_commandLine->selectPreviousItem();
	ui->_commandLine->setFocus();
}

void CMainWindow::clearCommandLineAndRestoreFocus()
{
	ui->_commandLine->resetToLastSelected(true);
	_currentFileList->setFocusToFileList();
}

void CMainWindow::appendCurrentItemToCommandLine(bool fullPath)
{
	if (!_currentFileList || _currentFileList->currentItemHash() == 0)
		return;

	const CFileSystemObject item = _controller->itemByHash(_currentFileList->panelPosition(), _currentFileList->currentItemHash());
	QLineEdit* lineEdit = ui->_commandLine->lineEdit();
	QString text = lineEdit->text();
	if (!text.isEmpty())
		text += ' ';

	text += shellQuotedPath(fullPath ? toNativeSeparators(item.fullAbsolutePath()) : item.fullName().toString());
	lineEdit->setText(text);
}

void CMainWindow::rebuildProgramsMenu()
{
	ui->menuPrograms->clear(); // Deletes the actions the menu owns; actionConfigure_programs belongs to the window
	for (size_t i = 0; i < _userPrograms.size(); ++i)
	{
		const UserProgram& program = _userPrograms[i];
		QString text = program.name;
		text.replace('&', QStringLiteral("&&")); // Not a mnemonic marker

		QAction* action = ui->menuPrograms->addAction(userProgramIcon(program), text);
		action->setShortcut(userProgramShortcut(i));
		connect(action, &QAction::triggered, this, [this, i] { runUserProgram(_userPrograms[i]); });
	}

	if (!_userPrograms.empty())
		ui->menuPrograms->addSeparator();
	ui->menuPrograms->addAction(ui->actionConfigure_programs);
}

void CMainWindow::configureUserPrograms()
{
	if (!_currentFileList || !_otherFileList)
		return;

	CUserProgramsDialog dialog{ _userPrograms, placeholderValues(), [this](const UserProgram& program) { runUserProgram(program); }, this };
	if (dialog.exec() != QDialog::Accepted)
		return;

	_userPrograms = dialog.programs();
	saveUserPrograms(_userPrograms);
	rebuildProgramsMenu();
}

void CMainWindow::runUserProgram(const UserProgram& program)
{
	if (!_currentFileList || !_otherFileList)
		return;

	const QString errorTitle = tr("Cannot run %1").arg(program.name);
	const PlaceholderValues values = placeholderValues();
	auto commandLine = expandPlaceholders(program.commandLine, values);
	if (!commandLine)
	{
		QMessageBox::warning(this, errorTitle, placeholderErrorText(commandLine.error()));
		return;
	}

	if (program.editBeforeRunning)
	{
		QInputDialog dialog{ this };
		dialog.setWindowTitle(program.name);
		dialog.setLabelText(tr("Command line:"));
		dialog.setTextValue(*commandLine);
		dialog.setMinimumWidth(dialog.fontMetrics().averageCharWidth() * 100);
		if (dialog.exec() != QDialog::Accepted || dialog.textValue().trimmed().isEmpty())
			return;

		*commandLine = dialog.textValue();
	}

	const QString workingDir = workingDirFor(program, values);
	if (const qsizetype maxLength = CShellCommand::maxCommandLength(workingDir); commandLine->size() > maxLength)
	{
		QMessageBox::warning(this, errorTitle, commandLineTooLongText(commandLine->size(), maxLength));
		return;
	}

#ifdef _WIN32
	// A console program launched directly closes its console on exit: keeping it open takes the shell
	const auto invocation = program.keepTerminalOpen ? OsShell::guiProgramInvocation(*commandLine, workingDir) : OsShell::directInvocation(*commandLine, workingDir);
	if (invocation)
		launchProgram(this, *invocation);
	else if (const auto started = CShellCommand::startInOwnConsole(*commandLine, workingDir, program.keepTerminalOpen); !started)
		showLaunchError(this, errorTitle, started.error());
#else
	const auto started = program.runInTerminal ? OsShell::runCommandLineInTerminal(*commandLine, workingDir, program.keepTerminalOpen) : OsShell::runCommandLineDetached(*commandLine, workingDir);
	if (!started)
		showLaunchError(this, errorTitle, started.error());
#endif
}

PlaceholderValues CMainWindow::placeholderValues() const
{
	const auto cursorItemPath = [this](const CPanelWidget* panel) {
		const CFileSystemObject item = _controller->itemByHash(panel->panelPosition(), panel->currentItemHash());
		return item.isCdUp() ? QString{} : item.fullAbsolutePath();
	};

	PlaceholderValues values{
		.currentDir = _currentFileList->currentDirPathNative(),
		.currentItem = cursorItemPath(_currentFileList),
		.selection = {},
		.otherDir = _otherFileList->currentDirPathNative(),
		.otherItem = cursorItemPath(_otherFileList),
	};

	for (const CFileSystemObject& item : _controller->panel(_currentFileList->panelPosition()).selectedItemsOrCurrentItem())
		values.selection.push_back(item.fullAbsolutePath());

	return values;
}

void CMainWindow::refresh()
{
	if (!_currentFileList)
		return;

	const Panel p = _currentFileList->panelPosition();

	// The icons are refetched too, for overlay changes the shell never reported, and the thumbnails, for one that failed.
	// markIconsStale runs after readCommittedContents returns: it calls the listeners, which must not run under the panel lock.
	std::vector<QString> paths;
	_controller->panel(p).readCommittedContents([&paths](const QString& /*folder*/, const FileListHashMap& contents) {
		paths.reserve(contents.size());
		for (const auto& entry : contents)
			paths.push_back(entry.second.fullAbsolutePath());
	});
	_iconProvider.markIconsStale(paths);
	_thumbnailProvider.dropCache();

	_controller->refreshPanelContents(p);
}

void CMainWindow::findFiles()
{
	if (!_currentFileList)
		return;

	// Deletes itself on close
	auto* fileSearchUi = new CFilesSearchWindow(searchInFieldTextFor(_controller->panel(_currentFileList->panelPosition())), _iconProvider, nullptr);
	trackToolWindow(fileSearchUi);
	fileSearchUi->show();
}

void CMainWindow::showHiddenFiles()
{
	_controller->setShowHiddenFiles(ui->action_Show_hidden_files->isChecked());
}

void CMainWindow::showAllFilesFromCurrentFolderAndBelow()
{
	if (_currentFileList)
		_controller->showAllFilesFromCurrentFolderAndBelow(_currentFileList->panelPosition());
}

void CMainWindow::openSettingsDialog()
{
	CSettingsDialog settings;
	settings.addSettingsPage(new CSettingsPageInterface(&settings));
	settings.addSettingsPage(new CSettingsPageOperations(&settings));
	settings.addSettingsPage(new CSettingsPageEdit(&settings));
	settings.addSettingsPage(new CSettingsPageOther(&settings));
	settings.exec();
}

void CMainWindow::calculateStatistics()
{
	if (!_currentFileList)
		return;

	const auto items = withoutItemsCoveredByOthers(_controller->panel(_currentFileList->panelPosition()).selectedItemsOrCurrentItem(), FolderLinks::Followed);
	std::vector<QString> paths;
	paths.reserve(items.size());
	for (const CFileSystemObject& item : items)
		paths.push_back(item.fullAbsolutePath());

	if (paths.empty())
		return;

	auto* statsWindow = new CFileStatsWindow(this, std::move(paths), *_controller, _iconProvider);
	trackToolWindow(statsWindow);
	WidgetUtils::centerWidgetOnScreen(statsWindow, 0.7);
}

void CMainWindow::calculateEachFolderSize()
{
	if (_currentFileList)
		_currentFileList->calculateEachFolderSize();
}

void CMainWindow::compareFiles()
{
	if (!_currentFileList)
		return;

	const Panel otherPanel = _otherFileList->panelPosition();
	const auto files = filesToCompare(_controller->currentItem(_currentFileList->panelPosition()), _controller->currentItem(otherPanel),
		_controller->currentFolderPath(otherPanel));
	if (!files)
	{
		showUserMessage(this, files.error());
		return;
	}

	CFileComparator comparator{ files->pathA, files->pathB };
	const bool finished = waitWithProgressDialog(this, tr("Comparing files"), tr("Comparing the selected files..."), [&comparator] { return comparator.finished(); },
		[&comparator](CSimpleProgressDialog& dialog) { dialog.setValue(comparator.percent()); });
	if (finished && comparator.result())
		showUserMessage(this, fileComparisonResultMessage(*comparator.result(), *files));
}

void CMainWindow::compareFolders()
{
	CFolderComparison comparison{ _controller->panel(Panel::LeftPanel).currentDirPathPosix(), _controller->panel(Panel::RightPanel).currentDirPathPosix() };
	const bool finished = waitWithProgressDialog(this, tr("Comparing folders"), tr("Scanning both folders..."), [&comparison] { return comparison.finished(); },
		[&comparison](CSimpleProgressDialog& dialog) {
			if (const std::optional<int> percent = comparison.percent())
			{
				dialog.setLabelText(tr("Comparing file contents..."));
				dialog.setValue(*percent);
			}
		});
	if (!finished || !comparison.result())
		return;

	auto* comparisonWindow = new CFolderComparisonWindow(this, comparison, *_controller);
	trackToolWindow(comparisonWindow);
	WidgetUtils::centerWidgetOnScreen(comparisonWindow, 0.7);
	comparisonWindow->show();
}

void CMainWindow::findDuplicateFiles()
{
	if (!_currentFileList)
		return;

	auto* window = new CDuplicateFilesWindow(*this, searchInFieldTextFor(_controller->panel(_currentFileList->panelPosition())), *_controller, _pluginEngine);
	trackToolWindow(window);
	window->show();
}

void CMainWindow::batchRename()
{
	if (!_currentFileList)
		return;

	const auto items = _controller->panel(_currentFileList->panelPosition()).selectedItemsOrCurrentItem();
	if (items.empty())
		return;

	CBatchRenameDialog dialog{ this, items };
	dialog.exec();
	_controller->refreshUnwatchedViews();
}

void CMainWindow::checkForUpdates()
{
	QSettings().setValue(KEY_LAST_UPDATE_CHECK_TIMESTAMP, QDateTime::currentDateTime());
	CUpdaterDialog(this, REPO_NAME, RELEASE_ASSET_NAME, VERSION_STRING).exec();
}

void CMainWindow::about()
{
	showAboutDialog(this, _pluginEngine.activePluginInfo());
}

void CMainWindow::reportBug()
{
	ReportBugDialog::show(this, loggerInstance<CLoggerInMemory>(), QUrl("https://github.com/" + REPO_NAME + "/issues/new"));
}

void CMainWindow::settingsChanged()
{
	_iconProvider.settingsChanged();
	_thumbnailProvider.settingsChanged();
	ui->leftPanel->onSettingsChanged();
	ui->rightPanel->onSettingsChanged();
}

void CMainWindow::focusChanged(QWidget * /*old*/, QWidget * now)
{
	if (!now)
		return;

	// Not the quick viewer: the panel it covers takes no commands
	if (WidgetUtils::widgetBelongsToHierarchy(now, _leftPanelDisplayController.panelWidget()))
		currentPanelChanged(Panel::LeftPanel);
	else if (WidgetUtils::widgetBelongsToHierarchy(now, _rightPanelDisplayController.panelWidget()))
		currentPanelChanged(Panel::RightPanel);
}

void CMainWindow::activatePanelPressedIn(QWidget* pressed)
{
	if (pressed->window() != this)
		return;

	if (CPanelWidget* inactivePanel = otherPanelDisplayController().panelWidget(); WidgetUtils::widgetBelongsToHierarchy(pressed, inactivePanel))
		inactivePanel->setFocusToFileList(Qt::MouseFocusReason);
}

void CMainWindow::onPanelContentsChanged(Panel p, qulonglong tabId, FileListRefreshCause /*operation*/, const PanelContentsChange& /*change*/)
{
	if (tabId == _controller->activeTabId(p))
		updatePathBarAndWindowTitle(p);
}

void CMainWindow::onPanelContentsInvalidated(Panel p, qulonglong tabId)
{
	// The tab's folder has already changed, so these are updated now rather than left showing the folder we came
	// from for however long the listing takes.
	if (tabId == _controller->activeTabId(p))
		updatePathBarAndWindowTitle(p);
}

void CMainWindow::updatePathBarAndWindowTitle(Panel p)
{
	if (_currentFileList && p == _currentFileList->panelPosition())
		ui->fullPath->setText(_controller->panel(p).currentDirPathNative());

	updateWindowTitleWithCurrentFolderNames();
}

void CMainWindow::initCore()
{
	ui->leftPanel->init(_controller, _shellOperations, _iconProvider, _thumbnailProvider);
	ui->rightPanel->init(_controller, _shellOperations, _iconProvider, _thumbnailProvider);

	_controller->activePanelChanged((Panel)QSettings().value(KEY_LAST_ACTIVE_PANEL, (int)Panel::LeftPanel).toInt());

	connect(qApp, &QApplication::focusChanged, this, &CMainWindow::focusChanged);
	new CMousePressObserver(this, [this](QWidget* pressed) { activatePanelPressedIn(pressed); });
	connect(std::addressof(CSettingsNotifier::instance()), &CSettingsNotifier::settingsChanged, this, &CMainWindow::settingsChanged);

	_pluginEngine.loadPlugins();
	for (const auto& pluginMenuEntries : _pluginEngine.toolMenuEntries())
		createToolMenuEntries(ui->menuCommands, pluginMenuEntries);

	_currentFileList = ui->leftPanel;
	_otherFileList = ui->rightPanel;

	connect(&ui->leftPanel->fileListInteraction(), &CFileListInteraction::ctrlEnterPressed, this, [this] { appendCurrentItemToCommandLine(false); });
	connect(&ui->rightPanel->fileListInteraction(), &CFileListInteraction::ctrlEnterPressed, this, [this] { appendCurrentItemToCommandLine(false); });
	connect(&ui->leftPanel->fileListInteraction(), &CFileListInteraction::ctrlShiftEnterPressed, this, [this] { appendCurrentItemToCommandLine(true); });
	connect(&ui->rightPanel->fileListInteraction(), &CFileListInteraction::ctrlShiftEnterPressed, this, [this] { appendCurrentItemToCommandLine(true); });

	connect(ui->leftPanel, &CPanelWidget::currentItemChangedSignal, this, &CMainWindow::currentItemChanged);
	connect(ui->rightPanel, &CPanelWidget::currentItemChangedSignal, this, &CMainWindow::currentItemChanged);

	connect(ui->leftPanel, &CPanelWidget::itemActivated, this, &CMainWindow::itemActivated);
	connect(ui->rightPanel, &CPanelWidget::itemActivated, this, &CMainWindow::itemActivated);

	// The path bar and title are updated here too: switching to a tab whose listing is still current sends no contents notification
	const auto onActiveTabChanged = [this](const Panel p) {
		if (_currentFileList)
			_commandLineCompleter.setModel(_currentFileList->model());
		updatePathBarAndWindowTitle(p);
	};
	connect(ui->leftPanel, &CPanelWidget::activeTabChanged, this, [onActiveTabChanged] { onActiveTabChanged(Panel::LeftPanel); });
	connect(ui->rightPanel, &CPanelWidget::activeTabChanged, this, [onActiveTabChanged] { onActiveTabChanged(Panel::RightPanel); });

	for (const CPanelWidget* panel : { ui->leftPanel, ui->rightPanel })
		connect(panel, &CPanelWidget::duplicateTabOnOtherSideRequested, this, [this, panel](const int index) { duplicateTabOnOtherSide(*panel, index); });

	ui->leftPanel->fileListInteraction().addEventObserver(this);
	ui->rightPanel->fileListInteraction().addEventObserver(this);

	initButtons();
	initActions();

	ui->leftPanel->initPanel(Panel::LeftPanel);
	ui->rightPanel->initPanel(Panel::RightPanel);

	ui->fullPath->clear();

	ui->leftWidget->setCurrentIndex(0); // PanelWidget
	ui->rightWidget->setCurrentIndex(0); // PanelWidget

	// Through the controller so it attaches to every tab of the side, not just the one active right now.
	_controller->setPanelContentsChangedListener(Panel::LeftPanel, this);
	_controller->setPanelContentsChangedListener(Panel::RightPanel, this);

	connect(_uiThreadTimer, &QTimer::timeout, this, &CMainWindow::uiThreadTimerTick);
	// Must stay above 20 ms: Qt on Windows runs a shorter coarse timer as a precise multimedia timer with 1 ms resolution.
	_uiThreadTimer->start(33);

	connect(_historyAutosaveTimer, &QTimer::timeout, this, [this] { _controller->saveHistory(); });
	_historyAutosaveTimer->start(5 * 60 * 1000);
}

void CMainWindow::createToolMenuEntries(QMenu* menu, const std::vector<CPluginProxy::MenuTree>& menuEntries)
{
	assert_r(menu);
	menu->addSeparator();
	for (const auto& menuTree : menuEntries)
		addToolMenuEntriesRecursively(menuTree, menu);
}

void CMainWindow::addToolMenuEntriesRecursively(const CPluginProxy::MenuTree& entry, QMenu* parentMenu)
{
	assert_r(parentMenu);
	if (entry.children.empty())
	{
		const auto handler = entry.handler;
		QObject::connect(parentMenu->addAction(entry.icon, entry.name), &QAction::triggered, [handler](bool) {handler(); });
	}
	else
	{
		QMenu* submenu = parentMenu->addMenu(entry.icon, entry.name);
		for (const auto& childEntry : entry.children)
			addToolMenuEntriesRecursively(childEntry, submenu);
	}
}

CPanelDisplayController& CMainWindow::currentPanelDisplayController()
{
	const auto panel = _controller->activePanelPosition();
	if (panel == Panel::RightPanel)
		return _rightPanelDisplayController;
	else
	{
		assert_r(panel != Panel::UnknownPanel);
		return _leftPanelDisplayController;
	}
}

CPanelDisplayController& CMainWindow::otherPanelDisplayController()
{
	const auto panel = _controller->activePanelPosition();
	if (panel == Panel::RightPanel)
		return _leftPanelDisplayController;
	else
	{
		assert_r(panel != Panel::UnknownPanel);
		return _rightPanelDisplayController;
	}
}

bool CMainWindow::fileListReturnPressed()
{
	if (!_currentFileList)
		return false;

	return executeCommand(ui->_commandLine->currentText());
}

QString CMainWindow::currentItemPath() const
{
	return _currentFileList ? _controller->itemByHash(_currentFileList->panelPosition(), _currentFileList->currentItemHash()).fullAbsolutePath() : QString{};
}

QString CMainWindow::currentItemPathForViewer() const
{
	if (!_currentFileList)
		return {};

	const Panel side = _currentFileList->panelPosition();
	const CFileSystemObject item = _controller->itemByHash(side, _currentFileList->currentItemHash());
	return item.isCdUp() ? _controller->panel(side).currentDirPathPosix() : item.fullAbsolutePath();
}

void CMainWindow::openViewerWindow(const QString& requiredCategory)
{
	const QString path = currentItemPathForViewer();
	CFileCommanderViewerPlugin* plugin = _pluginEngine.viewerForFile(path, requiredCategory);
	if (!plugin)
		return;

	auto* window = new CViewerWindow(plugin->createViewer(), plugin->category());
	trackToolWindow(window);

	window->loadFile(path);
	WidgetUtils::placeCascaded<CViewerWindow>(window);
	window->showNormal();
	window->activateWindow();
	window->raise();
}

void CMainWindow::quickViewCurrentFile()
{
	// No viewer for the item: the previous one stays on display
	const QString path = currentItemPathForViewer();
	if (CFileCommanderViewerPlugin* plugin = _pluginEngine.viewerForFile(path))
		otherPanelDisplayController().quickView().showFile(*plugin, path);
}

void CMainWindow::registerFileOperationDialog(CFileOperationDialog* dialog)
{
	_activeFileOperationDialogs.push_back(dialog);
	connect(dialog, &QObject::destroyed, this, &CMainWindow::onFileDialogFinished);
}

void CMainWindow::onFileDialogFinished(QObject* object)
{
	const size_t count = std::erase(_activeFileOperationDialogs, object);
	assert_and_return_r(count > 0, );
}

void CMainWindow::trackToolWindow(QMainWindow* window)
{
	_toolWindows.push_back(window);
	connect(window, &QObject::destroyed, this, [this, window] { std::erase(_toolWindows, window); });
}
