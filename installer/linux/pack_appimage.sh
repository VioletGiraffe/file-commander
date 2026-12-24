#!/bin/sh
# Packs an AppDir that linuxdeploy deployed into an AppImage: pack_appimage.sh <AppDir> <output file>
# Runs appimagetool directly: linuxdeploy's AppImage plugin passes it no mksquashfs options.
# zstd level 19 with 1 MB blocks, squashfs's maximum: about 9% smaller than appimagetool's 128 KB blocks at the default level.
# appimagetool chose 128 KB for startup time (its issue #64); the smaller download is preferred here.
# Other compressors measured: doc/appimage-compression.md.
# Expects appimagetool-<arch>.AppImage and runtime-<arch> in the current folder.
set -e
# Strips what linuxdeploy leaves: it skips files it did not copy (the plugins) and libraries whose RPATH starts with $ (aqt's ICU)
find "$1" -type f | while IFS= read -r path; do
	case "$(file -b "$path")" in
		ELF*", not stripped")
			echo "Stripping $path"
			strip --strip-unneeded "$path" || exit 1
			;;
	esac
done
arch=$(uname -m)
# --runtime-file: without it, appimagetool downloads the runtime itself, with no retries
# --no-appstream: appimagetool expects the AppStream metadata to be named after the desktop file, the AppStream standard after the
#   application's id; CI validates the metadata itself
ARCH=$arch "./appimagetool-$arch.AppImage" --comp zstd --runtime-file "runtime-$arch" --no-appstream \
	--mksquashfs-opt=-Xcompression-level --mksquashfs-opt=19 --mksquashfs-opt=-b --mksquashfs-opt=1M \
	"$1" "$2"
