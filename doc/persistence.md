# Persistence and settings

`CSettings` wraps `QSettings`; the application and organization names determine the platform store. The GUI and the
terminal UI set the same names, so they share every setting. Core keys live in `file-commander-core/include/settings.h`;
UI keys are file-local defines at the top of the `.cpp` that owns them (`cmainwindow.cpp`, `panel/tabviewstates.cpp`).
The colour scheme and theme choices are stored by qtutils' `CThemeController`, under its own keys.

## Ownership

`CController` owns persistent navigation state:

- one entry per tab holding its id, path, cursor hash and sorting;
- the active position;
- the active tab's back/forward history;
- the side-wide visited-location log;
- the last directory visited on each volume, per side, which `switchToVolume` returns to.

Legacy single-path settings migrate to one tab. Tab state is saved after committed panel updates, with duplicate
signatures suppressed so watcher refreshes do not rewrite unchanged settings, and at shutdown unconditionally: among
instances sharing the settings, the one closed last wins. History is saved
periodically and at shutdown rather than on every navigation.

UI-only state remains outside the controller. `CPanelWidget` persists every tab's view, column layout and thumbnail sizes under its
own key, written once at close, and the main window or individual widgets own their geometry and splitter state.
That store is keyed by tab id, not by tab position, so it stays correct against a controller store written at a
different time: an unknown id is ignored and a tab with no entry falls back to defaults. Ids are never reused, so a
stale entry is stale, never wrong. See [tabs.md](tabs.md) for the identity and lifetime
boundaries between core tabs and UI tab state.
