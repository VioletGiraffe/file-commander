#!/bin/sh
# Removes the Qt plugins fcterm never loads, and the libraries only they use, from a terminal-only AppDir: remove_gui_plugins.sh <AppDir>
# linuxdeploy's Qt plugin deploys them for any executable that links QtGui, with no option to leave them out.
# fcterm reads images without a QGuiApplication, so no platform plugin loads; it refuses SVG.
# Run after linuxdeploy.
set -e
appdir=$(realpath "$1")
plugins=$appdir/usr/plugins
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT

: > "$work/removed-plugins"
: > "$work/kept-plugins"
for plugin in $(find "$plugins" -type f -name '*.so'); do
	case ${plugin#"$plugins"/} in
		platforms/*|platformthemes/*|platforminputcontexts/*|xcbglintegrations/*|imageformats/libqsvg.so) echo "$plugin" >> "$work/removed-plugins" ;;
		*) echo "$plugin" >> "$work/kept-plugins" ;;
	esac
done

# The AppDir's libraries that the given files load, sorted; the Qt install's library path would resolve Qt outside the AppDir
appdir_libraries() {
	for file in "$@"; do env -u LD_LIBRARY_PATH ldd "$file"; done | awk '$2 == "=>" && $3 ~ /^\// { print $3 }' | while read -r path; do
		path=$(realpath "$path")
		case $path in "$appdir"/*) echo "$path" ;; esac
	done | sort -u
}

appdir_libraries $(cat "$work/removed-plugins") > "$work/removed-uses"
appdir_libraries "$appdir/usr/bin/fcterm" $(cat "$work/kept-plugins") > "$work/kept-uses"
for library in $(comm -23 "$work/removed-uses" "$work/kept-uses") $(cat "$work/removed-plugins"); do
	echo "Removed: ${library#"$appdir"/}"
	rm "$library"
done
find "$plugins" -type d -empty -delete
