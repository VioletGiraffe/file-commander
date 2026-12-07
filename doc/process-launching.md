# Process launching

Every way the app starts another process, how the command line runs commands and shows their output, and what
happens to running commands when the app exits.

## Entry points

| Trigger | Start here | Mechanism |
|---|---|---|
| Activating an executable in a panel | `CController::itemActivated` returns the path with `isProgram`, `CMainWindow::itemActivated` launches it | `OsShell::runExecutable`: `ShellExecuteExW` on Windows, `QProcess::startDetached` elsewhere. Off Windows, an executable file must also start like a program: `OsShell::isProgramFile` |
| Activating any other file | `CController::itemActivated` returns the path, `CMainWindow::itemActivated` opens it | The OS file association: `OsShell::openWithDefaultApplication` on Windows, `QDesktopServices::openUrl` elsewhere |
| Open With in a file's context menu (Linux, FreeBSD, macOS) | `FileContextMenu` (`qt-app/src/panel/`) | Linux and FreeBSD: `XdgApplications::openInApplication` runs the desktop entry's Exec, through `OsShell::startDetached`, or in a terminal through `OsShell::runCommandLineInTerminal` when the entry asks for one. macOS: `OsShell::openInApplication`, through `NSWorkspace` |
| Show in File Manager, Properties in a context menu (Linux, FreeBSD) | `FreedesktopShell` (`qt-app/src/panel/`) | A call to `org.freedesktop.FileManager1` over D-Bus, which starts the file manager when it is not running. Without a provider (PCManFM has none), Show in File Manager opens the folder with qtutils' `openUrl`, nothing selected, and Properties is not offered |
| Get Info in a context menu (macOS) | `MacShell::showInfoInFinder` | `osascript` with a fixed script that gets the paths as its arguments; a failure shows its error output. The first use asks the user to let the app control Finder: `NSAppleEventsUsageDescription` in `qt-app/resources/Info.plist` gives the reason |
| Edit (F4), when the Edit settings choose an external editor | `CMainWindow::editFileInExternalEditor` | `QProcess::startDetached` with the configured editor; `open -a` on macOS |
| Terminal UI: activating a file, Edit (F4), Open shell here (Ctrl+O) | `CTuiPanel`, `ctuiprograms.cpp` | `CTuiApplication::runInTerminal` hands the terminal to the program and waits for it. The editor comes from `VISUAL` or `EDITOR`, else a fallback found in `PATH`. The shell comes from `SHELL` (`COMSPEC` on Windows), else `/bin/sh` (`cmd.exe`). A document opens in its default application when a desktop can show it, else in the terminal UI's viewer |
| Open terminal | `OsShell::openTerminal` | `OsShell::terminalCommand`: the configured terminal, else a detected one; elevated through `OsShell::runExe` on Windows; `open -a` on macOS |
| Thumbnails in a file list (Linux, FreeBSD) | `CThumbnailProvider`'s pool calls qtutils' `systemThumbnail` | The installed thumbnailer for the file's MIME type, through `QProcess`, under bubblewrap when it works: the file system read-only, no network, nothing writable but a private `/tmp`. Killed after 10 s, and at exit. Not run for a file it failed on, recorded in the cache's `fail/` folder, until the file changes. The output has GNOME's file name in `/tmp`: Ubuntu's AppArmor profile lets `evince-thumbnailer` write nowhere else |
| Command line | `CMainWindow::executeCommand` | `OsShell::runExecutable` for a GUI program (`OsShell::guiProgramInvocation`), else `CCommandOutputArea::run` |
| Programs menu | `CMainWindow::runUserProgram` | Placeholders expanded. Windows: `OsShell::runExecutable` for a line `OsShell::directInvocation` accepts, else `CShellCommand::startInOwnConsole`. Elsewhere: `OsShell::runCommandLineInTerminal` or `OsShell::runCommandLineDetached` |

Paths embedded in a shell command line go through `shellQuotedPath`: it quotes only where cmd or sh would misread the
path, so the same call serves the clipboard. A `%VAR%` in a path still expands under cmd, even quoted. The terminal
launch on Windows changes to the folder with a PowerShell or cmd command, quoted for that shell: the working folder
alone does not reliably reach the shell.

## Programs menu

User-defined command-line templates: `file-commander-core/src/userprograms` holds the model, storage and placeholder
expansion; `CUserProgramsDialog` edits them.

- The position in the list is the hotkey: the first 12 entries get Ctrl+Shift+F1 to F12.
- Placeholders expand in one pass, each value quoted by `shellQuotedPath`. A placeholder without a value, such as
  `{file}` with the cursor on `..`, stops the launch.
- On Windows the expanded line must fit cmd's 8191-character limit, `CShellCommand::maxCommandLength`. The limit covers
  cmd's whole command line: its own path, `/s /c` and the `pushd` included. The check also applies to a line launched
  directly, which bypasses cmd and could take more.

A program runs in a window of its own, never in an output pane: a console program gets a real console, with cursor
control and keyboard input. Nothing launched this way is tracked: no Stop button, no exit prompt, and it outlives the app.

Windows:

- A line without shell syntax whose program resolves launches directly, GUI or not: `ShellExecuteExW` gives a console
  program a new console, and opens a shortcut or a document through its association.
- Any other line, and a batch file, runs through `cmd /c` in a visible console that closes when the line finishes.
- "Keep the terminal open" makes that `cmd /k`, and sends everything but a GUI program through it: a console program
  launched directly closes its console on exit. A shortcut or a document then leaves a console window behind.

Linux and macOS, where nothing marks a program as GUI, so each program has a "Run in a terminal" setting:

- Set: the line goes into a script in the temp folder, which the terminal of "Open terminal" runs: after `-e` on
  Linux, except for the terminals `startTerminal` lists, and through `open -a` on macOS. A single path survives every
  terminal's way of parsing a command. The script deletes itself, then changes to the working folder: not every terminal passes its own on.
  "Keep the terminal open" ends the script in the user's `$SHELL`.
- Not set: `sh -c`, detached. sh's error messages reach nobody, so the line's leading word is looked up first with
  `command -v`, provided sh takes it literally: no quotes, expansions or assignments. Errors past that go unreported.

## Command line

### GUI programs bypass the shell (Windows)

`cmd /c` waits for a GUI program to exit. Run through the shell, `notepad file.txt` would hold an empty output pane open,
be listed as running when the app exits, and be killed by Terminate.

`OsShell::guiProgramInvocation` lets a line launch directly when all of these hold:

- No shell syntax: `%` anywhere, or `& | < > ^ ( )` outside quotes, sends the line to the shell.
- The program resolves in cmd's search order: the working directory unless `NoDefaultCurrentDirectoryInExePath` is
  set, then `PATH`, trying the `PATHEXT` extensions.
- `SHGetFileInfo(SHGFI_EXETYPE)` reports a GUI executable.

The exception is `cmd` without arguments: it launches directly into its own console window. Through the shell it would
read the null stdin and exit at once. In a UNC folder it starts in the app's directory and runs `pushd` into the folder.

A check that cannot decide also sends the line to the shell. The arguments are passed on as typed: the program parses its
own command line. POSIX has no equivalent: `sh` returns at once for `open` and for `&`, and nothing marks a program as GUI.

### Everything else runs through the shell

`CShellCommand` runs `cmd.exe /s /c "pushd "<dir>" && <command>"`, or `/bin/sh -c <command>` in the working directory.

- `pushd`, not the process working directory: cmd does not support a UNC current directory, and `pushd` maps a
  temporary drive letter. `&&` keeps the command from running when the folder is gone.
- `/s` strips only the outermost quotes, so the directory can be quoted and a folder name may contain `&`.
- Qt passes `CREATE_NO_WINDOW` whenever the parent has no console, so no console window appears.
- stdin is the null device: a prompt reads end of input and continues (`pause`, `set /p`) or fails (`choice`), and
  `del *` deletes nothing.

### Output

stdout and stderr share one pipe, which preserves their interleaving. A child writing into a pipe instead of a console
switches to block buffering, so output arrives in lumps; only a pseudoconsole would change that.

Output decodes as UTF-8 until the first invalid sequence, then in the legacy encoding for the rest of the command:

- Windows: the OEM code page. cmd and console programs write to a pipe in the console code page, and a new console
  starts in the OEM one. Characters outside it are already `?` when cmd writes them.
- POSIX: the locale's encoding.

Rejected for Windows:

- `chcp 65001` before the command. Under the windowless console, cmd's built-in commands kept writing OEM bytes with
  65001 active; runs of the identical command line disagreed.
- Decoding the code page by name through Qt. Qt's Windows build has no ICU, so names beyond the UTF encodings do not
  resolve. The OEM decoder calls `MultiByteToWideChar` and holds back a double-byte character split between chunks.

The switch is one-way: a UTF-8 tool that follows legacy output within one command line shows garbled.

Terminal escape sequences are removed from the output: the pane shows plain text and cannot honour cursor movement.
Colours are not rendered either: most programs emit none into a pipe.

## Output panes

`CCommandOutputArea` sits below the panels and holds one `CCommandOutputPane` per running command, side by side.

| Aspect | Behaviour | Reason |
|---|---|---|
| Concurrency | Commands run in parallel, each in its own pane | |
| Claim | A command gets a pane at its first output, or once it outlives a short delay | `copy`, `ren` and `mkdir` finish silently and never touch the UI |
| Reuse | A new command takes over a pane exactly when that pane may close on its own | One rule: output kept for any reason is never recycled |
| Auto-close | A finished pane counts down and closes | |
| Kept open | A failure, a pin, a selection or a scroll cancels the countdown; hovering pauses it | The output is being read, or needs reading |
| Finish line | The output ends with how the command ended: exit code, termination, crash or start failure, and its run time; green for exit code 0, yellow for termination, red otherwise. Exit codes with the high bit set (NTSTATUS) print in hex | The header status is too narrow for the details, and does not survive copying |
| Stop button | Shown while the command runs; ends its process tree. A stopped pane closes and is reused like a successful one | |
| Close button | Enabled once the command has finished | A running command's pane is never closed or reused, so its output always has a pane |
| Focus | A pane never takes focus when shown; it accepts focus on click, for selection and copy | Commands keep coming from the command line |
| View | Follows the tail unless scrolled up; no line wrapping; line count capped; carriage returns dropped | Console layout survives; a chatty command cannot grow the app without limit |

## Process trees and app exit

`QProcess::kill` reaches only `cmd.exe` or `sh`, never what the command launched, so each command owns its whole tree:

- Windows: a job object per command, joined at process creation through `PROC_THREAD_ATTRIBUTE_JOB_LIST` in
  `QProcess::setCreateProcessArgumentsModifier`. A job assigned after start misses whatever the shell launches first.
- POSIX: `setpgid` in `QProcess::setChildProcessModifier`, and `SIGTERM` to the group: processes get to clean up. A
  process that ignores `SIGTERM` survives exit; a second click on Stop sends `SIGKILL`. A process that starts its own
  session escapes both.
- The job has no `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`: a program the command started with `start` outlives the pane
  and the app, like a program started with `&` on POSIX. The cost: a crash of the app leaves the commands running.
- Terminating a command whose shell has exited does nothing: its job may still hold programs started with `start`.

Exit is blocked while any command runs:

- `CMainWindow::closeEvent` prompts before anything else closes, listing the running commands. **Terminate** ends
  their trees and exits; **Cancel** keeps the app open. A running file operation negotiates exit the same way in
  `CFileOperationDialog::closeEvent`.
- Logoff and shutdown do not prompt: Qt 6 emits `commitDataRequest` without closing windows, and the session ends
  the processes.
- A quit that bypasses `closeEvent`, such as `--test-launch`, reaches `CShellCommand`'s destructor, which terminates
  the tree.
- Whether macOS Cmd+Q and Dock Quit reach `closeEvent` is untested.

## Not implemented

- A graceful Ctrl+C: deferred for its complexity, and untested on Linux and macOS; see below.
- A pseudoconsole (ConPTY): line buffering, colour, interactive prompts and Ctrl+C, at the cost of a terminal emulator.
- Dismissing the exit prompt when the last command finishes while it is open; an "Exit when finished" option.

### Graceful Ctrl+C: tested findings

Tested on Windows with scripts outside the app:

- Each command has its own hidden console: Qt passes `CREATE_NO_WINDOW` for an app without a console, and never
  `CREATE_NEW_PROCESS_GROUP`, which would disable Ctrl+C. An event sent to one console reaches only that command.
- The working sequence: `FreeConsole`, `AttachConsole(shell pid)`, `SetConsoleCtrlHandler(NULL, TRUE)`,
  `GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0)`. `ping -t` prints its statistics and cmd exits with `0xC000013A`
  (`STATUS_CONTROL_C_EXIT`).
- The sequence must run in a short-lived helper process, never in the app: the ignore flag from
  `SetConsoleCtrlHandler(NULL, TRUE)` is inherited, so every command started afterwards ignores Ctrl+C. With a handler
  routine instead of the flag, the sending process (a .NET test process; cause not found) hung inside the sequence.
- Ctrl+C ends the running program, not the command line: after it, `a & b` goes on to run `b`. `&&` stops: the
  interrupted program exits with a failure code.
- A batch file then prompts "Terminate batch job (Y/N)?" on stdin. At end of input the batch continues; with an open
  pipe the prompt waits forever.
- Freezing the shell stops the whole command line. With every cmd thread suspended before the event, the program
  still handles Ctrl+C, and cmd never starts the next command.
- The job can be terminated once `GetConsoleProcessList`, called in the helper, lists only the shell and the helper.
- Not covered by the freeze: a nested interpreter inside the command (`cmd /c`, `pwsh -c`), which is not frozen; a
  program that ignores Ctrl+C, which needs a timeout before the kill.

Not tested on POSIX:

- The counterpart: `SIGSTOP` to the shell, `SIGINT` to the group, `SIGKILL` once the other group members exit.
  Listing a group's members differs per platform.
- Without the freeze, `bash` (`/bin/sh` on macOS) runs the next command when the program catches `SIGINT` and exits
  normally; `dash` receives the signal and dies.
