# Plugin system

There are two unrelated mechanisms:

1. Native File Commander plugins implement `CFileCommanderPlugin` and are loaded by `CPluginEngine`.
2. Windows WCX archive modules are discovered by `CWcxPluginHost`; this is currently only a loader, not panel
   archive integration.

## Native plugin source map

| Concern | Source |
|---------|--------|
| ABI and base interfaces | `file-commander-core/src/plugininterface/cfilecommanderplugin.*`, `cfilecommanderviewerplugin.*`, `cfilecommandertoolplugin.*` |
| Plugin-to-application facade | `file-commander-core/src/plugininterface/cpluginproxy.h`, implemented by `file-commander-core/src/pluginengine/cpluginproxyimpl.*` |
| Viewer widget contract | `file-commander-core/src/plugininterface/cfileviewer.*` |
| Discovery and viewer selection | `file-commander-core/src/pluginengine/cpluginengine.*` |
| Viewer frames: quick view, F3 window | `qt-app/src/viewerwindow/` |
| Commands-menu materialization | `qt-app/src/cmainwindow.*` |

Each native library exports `pluginInterfaceVersion()` and `createPlugin()`. The engine resolves and checks the
version before calling the factory, and skips the library on mismatch or absence: the returned object's virtuals are
dispatched through the caller's vtable layout, so a stale plugin is undefined behaviour rather than a clean failure.
Bump `PLUGIN_INTERFACE_VERSION` in `cfilecommanderplugin.h` whenever these interfaces change. The engine then
supplies the proxy; `proxySet()` is the hook for proxy-dependent initialization. The interface headers are
authoritative for the ABI.

Each plugin links its own copy of the core and plugin API libraries, so a non-virtual call runs the caller's copy of
the code on the other module's object. `CPluginProxy` is therefore purely virtual: a plugin reaches application state only through
application code. The interfaces' layouts and the types passed through them, such as `CFileSystemObject`,
`FileListHashMap` and `ScaleFilter`, remain part of the ABI.

`main()` owns the plugin engine between the main window and controller in the destruction order. The engine owns
each plugin's instance, proxy, and library module. Teardown destroys the proxy first so its tagged background work
is retired while the plugin instance and module are still alive, then destroys the instance. Callbacks of thumbnail
requests are not retired with it: the thumbnail provider holds them until it is destroyed, after the engine. Modules stay
mapped until the process exits. Plugin destructors must not use their proxy.

## Viewers

A viewer plugin creates `CFileViewer` widgets; the app owns them through Qt parenting and frames them itself, in a
window (F3) or in a file panel (quick view). The widget never learns which, so:

- `loadFile()` is repeatable: quick view loads file after file into the same widget, keeping the user's view settings.
  A failed load shows the error inside the widget; no viewer puts up a dialog for it.
- Menus come from `addMenu()`, actions for the File menu from `addFileAction()`; both scope every shortcut to the
  widget. The hosting window shows the menus in its menu bar and the file actions in its File menu; the base class
  offers both as the context menu in both frames. A viewer whose child widget has a context menu of its own lists them
  below that menu's items: `appendViewerMenus()`.
- Dialogs are parented to the widget, and window decoration goes on it too: the F3 frame follows `windowIconChanged`.
- `closeFile()` precedes deleting, moving or renaming the viewed file or a folder holding it; a viewer that keeps its
  file open releases it there, keeping the content displayed if it can. Windows refuses to rename or move a folder while
  a file below it is open or any folder below it is being listed, so a viewer that scans a folder waits there for its listings to end.
  It is not called before the viewed file is overwritten: a viewer that keeps its file open should allow others to delete it, and goes on showing the old content.
- A failed `loadFile()` releases the previous file too: the host calls `closeFile()` only for the path it loaded last.

## Proxy and tab visibility

`CPluginProxy` exposes committed active-tab contents subscriptions, current/other-panel queries, UI-thread dispatch,
tagged work on the shared application pool, thumbnails from the cache that the file lists use too, scaling
with the application's image resizer, and menu registration. Plugins do not receive `CController` or `CPluginEngine` directly.

The controller publishes only a side's active tab and never publishes `onPanelContentsInvalidated`; subscribers
therefore receive a matching folder/list pair only after contents commit. Selection, current-item, and focus state
come from the tabs on screen. A controller-owned access gate serializes shutdown with proxy queries and UI
dispatch; once their backing state has been removed, those methods return empty or no-op internally.

Panel-content delivery does not copy the file-list map. A subscriber borrows the committed `FileListHashMap` by
reference while that panel's list mutex is held; the reference is valid only for the callback, and panel publication
cannot proceed until it returns. Copy only the data that must outlive the callback and keep the callback short.

## Discovery and viewer selection

`CPluginEngine::loadPlugins()` discovers platform libraries beside the application, skips symlinks, resolves the
factory, and retains both plugin and library objects. Consult the implementation for filename patterns.

Automatic viewer selection asks each viewer's `canViewFile()`, in three tiers:
1. Specialized viewers.
2. `ViewerCategory::SystemPreview`: the OS's previewers, which claim formats the specialized viewers also claim, and
   the OS's thumbnails for formats without a previewer.
3. `ViewerCategory::Text`: accepts essentially any file. Shift+F3 restricts selection to this category.

Preserve this ordering; plugin discovery order is not a priority mechanism.

Folders go through the same selection; only the folder viewer claims them. For `[..]` the app passes the folder that the
panel shows: the item's own path is the parent's.

## WCX status

On Windows, `CWcxPluginHost` (`file-commander-core/src/wcx/`, part of the core) loads `*.wcx64` libraries and
resolves a limited symbol subset. The non-Windows host is
a stub. No code mounts WCX contents as a `CPanel` filesystem, so the loader does not imply archive browsing.

Plugin `.pro` files are authoritative for sources, dependencies, output names, and platform branches.
