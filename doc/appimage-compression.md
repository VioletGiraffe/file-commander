# Linux AppImage compression

`installer/linux/pack_appimage.sh` packs with zstd level 19 and 1 MB squashfs blocks. The alternatives were measured
on the arm64 AppImages, repacked on a Raspberry Pi 4. Sizes are of the squashfs image; the 0.9 MB runtime comes on top.

| Compression | fcterm | GUI | Whole-image decompression, fcterm / GUI |
|---|---|---|---|
| zstd 19 (used) | 24.61 MB | 40.01 MB | 0.49 / 0.77 s |
| zstd 22 | same | -4 KB | - |
| xz | -13.8% | -12.7% | 2.60 / 4.03 s |
| xz with the arm64 BCJ filter | -17.2% | -17.1% | 2.57 / 3.95 s |

- xz needs a runtime of our own: the type2 runtime mounts only zstd and zlib images, and upstream means to keep it
  so ([type2-runtime#118](https://github.com/AppImage/type2-runtime/issues/118)).
- The arm64 BCJ filter needs mksquashfs 4.7 or later.
- Decompression: `unsquashfs -p 1` into tmpfs, image in the page cache, Cortex-A72 at the `ondemand` governor; two
  passes, spread under 1%. A launch reads only part of the image; launch time and x86_64 were not measured.
- ICU's data library is the largest item: 8.8 MB of each image after compression.
