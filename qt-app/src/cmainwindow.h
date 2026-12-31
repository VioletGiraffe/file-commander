#pragma once

#include "panel/filelistwidget/cfilelistinteraction.h"
#include "panel/cpaneldisplaycontroller.h"

#include "ccontroller.h"
#include "cpanel.h"
#include "plugininterface/cpluginproxy.h"
#include "userprograms/userprograms.h"


DISABLE_COMPILER_WARNINGS
#include <QCompleter>
#include <QMainWindow>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <vector>

namespace Ui {
	class CMainWindow;
}

class CPanelWidget;
class CFileOperationDialog;
class CFunctionKeyButton;
class CIconProvider;
class CLineEdit;
class CPluginEngine;
class CShellOperationRunner;
class CThumbnailProvider;
enum class TransferKind; // fileoperations/fileoperationtypes.h
enum class TransferPrompt; // fileoperationlaunch.h
struct OperationSummary; // fileoperations/fileoperationtypes.h
class QShortcut;
class QStackedWidget;

#ifndef _WIN32
namespace OsShell { struct TrashFailure; } // shell/cshell.h
#endif

class CMainWindow final : public QMainWindow,
		private FileListReturnPressedObserver,
		private PanelContentsChangedListener
{
public:
	explicit CMainWindow(CController& controller, CPluginEngine& pluginEngine, CShellOperationRunner& shellOperations, CIconProvider& iconProvider,
		CThumbnailProvider& thumbnailProvider, QWidget* parent = nullptr) noexcept;
	~CMainWindow() noexcept;
	[[nodiscard]] static CMainWindow* get();

	void updateInterface();
	// Thread-safe. Drains the UI queues on the main thread without waiting for the timer.
	void drainUiQueuesSoon();

	void initButtons();
	void initActions();

	// The transfer launch path (F5/F6, their buttons, and drag-and-drop) over the operation engine: it converts
	// the source paths and edited destination into a typed request and drives one CFileOperationDialog.
	// sourcePaths: "." and ".." must be left unresolved, see parseOperationPath()
	// onCompletion: called once the operation ends, if it started
	bool launchFileTransfer(TransferKind kind, const QStringList& sourcePaths, const QString& destinationDirectory,
		TransferPrompt promptPolicy, std::function<void(const OperationSummary&)> onCompletion = {});
	// Must precede deleting, moving or renaming these paths: a viewer may hold one of them open, an editor a folder below them.
	void releaseFilesWithin(const QStringList& paths);
	// One at a time: requires !movingFilesToTrash(). Asks for no confirmation. Never deletes permanently: the files that the trash cannot take stay.
	// onFinished: called on the UI thread with the files that are still there. Not called if this window is destroyed first.
	void moveFilesToTrash(QStringList paths, std::function<void(const QStringList& remainingPaths)> onFinished);
	[[nodiscard]] bool movingFilesToTrash() const noexcept { return _movingFilesToTrash; }

	// Returns the position that a new dialog should move() to (top left)
	[[nodiscard]] QPoint nextBackgroundDialogPosition(QSize dialogFrameSize) const;

protected:
	void closeEvent(QCloseEvent * e) override;
	void changeEvent(QEvent * e) override;
#ifdef _WIN32
	// Registers for, and then receives, the shell change notifications the icon cache depends on.
	void showEvent(QShowEvent * e) override;
	bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#endif
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
// UI slots
	void itemActivated(qulonglong hash, CPanelWidget * panel);
	void splitterContextMenuRequested(QPoint pos);

// File operations UI slots
	void copySelectedFiles(TransferPrompt promptPolicy);
	void moveSelectedFiles(TransferPrompt promptPolicy);
	void deleteFiles();
	void deleteFilesIrrevocably();
	// Shared by both delete slots: routes to the platform backend (native trash/shell) or the internal dialog.
	void performDeletion(bool toTrash);
	// The internal permanent-delete job. Irreversible: callers confirm first.
	void startPermanentDeletion(const QStringList& paths);
#ifndef _WIN32
	// Lists the items the trash refused and offers to delete them permanently
	void offerPermanentDeletion(const std::vector<OsShell::TrashFailure>& failures);
#endif
	void createFolder();
	void createFile();

// Selection slots
	void invertSelection();
	// Asks for the pattern, prefilled with "*"
	void selectItemsByPattern(bool selected);

// Other UI commands
	void viewFile();
	void viewFileInTextViewer();
	// The built-in editor, or the external program when the settings choose it
	void editFile();
	// Brings up the file's editor window if it has one
	void editFileInBuiltInEditor();
	void editFileInExternalEditor();
	void openTerminalInCurrentFolder(bool admin);
	// Windows: the Recycle Bin's own menu. Linux and FreeBSD: Empty Trash.
	void showTrashContextMenu();
	// Swaps the bottom command buttons' captions between their normal and Shift-modified variants
	void setShiftCaptions(bool shifted);
	[[nodiscard]] static bool shiftKeyHeld();
	void toggleQuickView();
	// Switches to the new tab, and ends a quick view covering it
	void duplicateTabOnOtherSide(const CPanelWidget& source, int tabIndex);
	void filterItemsByName();
	void currentItemChanged(Panel p, qulonglong itemHash);

	void toggleFullScreenMode(bool fullscreen);
	void toggleTabletMode(bool tabletMode);

// Command line
	// true if command was executed
	bool executeCommand(const QString& commandLineText);
	// Launches a GUI program directly, anything else through the shell with an output pane
	void runCommandLine(const QString& commandLine, const QString& workingDir);
	// Prompts, then terminates the running commands. False when the user cancels exiting.
	[[nodiscard]] bool terminateRunningCommandsForExit();
	void selectPreviousCommandInTheCommandLine();
	void clearCommandLineAndRestoreFocus();
	void appendCurrentItemToCommandLine(bool fullPath);

// Programs menu
	void rebuildProgramsMenu();
	void configureUserPrograms();
	void runUserProgram(const UserProgram& program);
	[[nodiscard]] PlaceholderValues placeholderValues() const;

// Main menu
	void refresh();
	void findFiles();
	void showHiddenFiles();
	void showAllFilesFromCurrentFolderAndBelow();
	void openSettingsDialog();
	void calculateStatistics();
	void calculateEachFolderSize();
	void compareFiles();
	void compareFolders();
	void findDuplicateFiles();
	void batchRename();
	void checkForUpdates();
	void reportBug();
	void about();

// Settings
	void settingsChanged();
	// Sets the window's gaps and the function key buttons' form from the theme in effect
	void applyTheme();

// Focus management
	void focusChanged(QWidget * old, QWidget * now);
	// Activates the inactive panel on a press anywhere in it by moving the focus there: the tab strip and the drive buttons, among others, take no focus themselves
	void activatePanelPressedIn(QWidget* pressed);

private:
	void onPanelContentsChanged(Panel p, qulonglong tabId, FileListRefreshCause operation, const PanelContentsChange& change) override;
	void onPanelContentsInvalidated(Panel p, qulonglong tabId) override;
	void updatePathBarAndWindowTitle(Panel p);

private:
	void initCore();

	void createToolMenuEntries(QMenu* menu, const std::vector<CPluginProxy::MenuTree>& menuEntries);
	void addToolMenuEntriesRecursively(const CPluginProxy::MenuTree& entry, QMenu* parentMenu);

	CPanelDisplayController& currentPanelDisplayController();
	CPanelDisplayController& otherPanelDisplayController();

	// For command line handling
	bool fileListReturnPressed() override;
	// Moves the focus to the other panel's file list; leaves a quick view on the other side to the focus chain
	bool fileListTabNavigation() override;

	// Viewers
	[[nodiscard]] QString currentItemPath() const;
	// For [..], the folder that the panel shows, not the parent folder
	[[nodiscard]] QString currentItemPathForViewer() const;
	// An empty requiredCategory picks the viewer by file type, see CPluginEngine::viewerForFile
	void openViewerWindow(const QString& requiredCategory);
	void quickViewCurrentFile();

	// Other
	void currentPanelChanged(Panel panel);

	// Timer
	void uiThreadTimerTick();

	// Window title management (#143)
	void updateWindowTitleWithCurrentFolderNames();

	void registerFileOperationDialog(CFileOperationDialog* dialog);
	// Every parentless top-level window this window opens: see ~CMainWindow
	void trackToolWindow(QMainWindow* window);
	void onFileDialogFinished(QObject* object);

private:
	Ui::CMainWindow* ui;
	static CMainWindow* _instance;

	QTimer* _uiThreadTimer = nullptr;
	QTimer* _historyAutosaveTimer = nullptr; // Periodically persists the visited-folders history so an abrupt exit doesn't lose it

	CController* const _controller;
	CPluginEngine& _pluginEngine;
	CShellOperationRunner& _shellOperations;
	CIconProvider& _iconProvider;
	CThumbnailProvider& _thumbnailProvider;
	CPanelWidget* _currentFileList = nullptr;
	CPanelWidget* _otherFileList = nullptr;
	CPanelDisplayController _leftPanelDisplayController, _rightPanelDisplayController;

	QCompleter _commandLineCompleter;
	CLineEdit* _commandLineEdit = nullptr; // owned by the command line

	enum { NormalWindow, MaximizedWindow } _windowStateBeforeFullscreen = NormalWindow;

	bool _movingFilesToTrash = false; // By moveFilesToTrash() only
	std::vector<CFileOperationDialog*> _activeFileOperationDialogs;
	std::vector<QMainWindow*> _toolWindows; // Parentless top-level windows: each deletes itself on close, ~CMainWindow deletes the rest

	std::vector<UserProgram> _userPrograms; // In Programs menu order

	// Bottom command buttons whose label reflects the Shift-modified action while Shift is held
	struct ShiftCaption { CFunctionKeyButton* button; QString normal; QString shifted; };
	std::vector<ShiftCaption> _shiftCaptions;

#ifdef _WIN32
	// SHChangeNotifyRegister's cookie, 0 until the first show: registering needs the native window.
	unsigned long _shellNotificationId = 0;
#endif
};
