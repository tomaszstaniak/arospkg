arospkg 0.8.7 fixes a fault that could crash apkg or freeze the system after a package was installed from the Shell. It was seen on the Raspberry Pi.

## Fixed

- Before an install, apkg and PkgManager check that the libraries a package needs are on the system. They used to open each library to check it. Opening freetype2.library this way left the Shell in a state where a later program run from it could write into freed memory: output went to the wrong file, apkg crashed, or the system froze. It happened most often after installing ImageOptim and then running apkg again in the same Shell. apkg now reads the library's version from its file in LIBS: without opening it.
- `apkg --version` shows the names of the toolchain and SDK instead of folders on the build machine.

## Updating

From 0.7.x or 0.8.x, close PkgManager and run `apkg self-update`, or use **About > Check for a newer version > Update arospkg**. From 0.4.x to 0.6.0, [follow the two-step update instructions](https://github.com/tomaszstaniak/arospkg/blob/main/docs/self-update.md).

Choose the archive for your system. Mainline x86_64 and Raspberry Pi builds remain experimental and need a nightly build of 2026-11-24 or later. Checksums are in `SHA256SUMS`.
