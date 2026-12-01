#!/bin/bash
# Installs the given packages on a CI runner, retrying the download while the package servers hang or fail.
# Only the download is ever interrupted: killing the installation could leave packages half-configured.
set -e

apt_options="-y --no-install-recommends"
for attempt in 1 2 3; do
  # Finished downloads stay cached: a retry fetches the rest
  if sudo timeout -k 10 120 sh -c 'apt-get update && apt-get install "$@"' sh $apt_options --download-only "$@"; then
    break
  fi
  if [ $attempt = 3 ]; then
    echo "::error::Package download failed: $*"
    exit 1
  fi
  echo "::warning::Package download attempt $attempt failed: $*"
  sleep 15
done

sudo apt-get install $apt_options --no-download "$@"
