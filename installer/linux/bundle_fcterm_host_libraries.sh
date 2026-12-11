#!/bin/sh
# Copies the libraries fcterm needs that linuxdeploy leaves to the host into <AppDir>/usr/lib/fcterm: bundle_fcterm_host_libraries.sh <AppDir>
# QtGui needs the GL, X11 and font libraries to load, though fcterm never calls them; a host without a desktop has none of them.
# Only fcterm finds the copies: they are its own dependencies, and the loader reuses a loaded library for every later request of its name.
# The GUI executable keeps the host's libraries, which must match the graphics driver.
# Run after linuxdeploy, on a host that has the libraries. Requires patchelf.
set -e
appdir=$(realpath "$1")
fcterm=$appdir/usr/bin/fcterm
private=$appdir/usr/lib/fcterm

# The Qt install's library path would resolve Qt outside the AppDir
resolved=$(env -u LD_LIBRARY_PATH ldd "$fcterm")
if echo "$resolved" | grep -q 'not found'; then
	echo "$resolved" >&2
	echo "$0: fcterm has unresolved libraries" >&2
	exit 1
fi

mkdir -p "$private"
needed=
for library in $(echo "$resolved" | awk '$2 == "=>" { print $1 "=" $3 }'); do
	name=${library%%=*}
	path=$(realpath "${library#*=}")
	case $path in "$appdir"/*) continue ;; esac
	case $name in
		# glibc and the compiler runtime: present on every host, and tied to its glibc
		libc.so.*|libm.so.*|libdl.so.*|libpthread.so.*|librt.so.*|libresolv.so.*|libutil.so.*|libstdc++.so.*|libgcc_s.so.*) continue ;;
	esac
	if [ -e "$appdir/usr/lib/$name" ]; then continue; fi

	cp "$path" "$private/$name"
	# Their own dependencies are each other and the AppImage's usr/lib
	patchelf --set-rpath '$ORIGIN:$ORIGIN/..' "$private/$name"
	needed="$needed --add-needed $name"
	echo "Bundled for fcterm: $name"
done

if [ -n "$needed" ]; then
	patchelf $needed --add-rpath '$ORIGIN/../lib/fcterm' "$fcterm"
fi
