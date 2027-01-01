apkg 1.1.1 makes PkgManager and apkg faster. It replaces apkg 1.1.0 on:

- AROS x86_64 ABIv1
- AROS x86_64 ABIv11
- AROS Raspberry Pi AArch64 ABIv1

The ABIv1 builds, for the PC and for the Raspberry Pi, need a nightly from 2026-11-24 or later.

## Fixed

- PkgManager shows the saved list much sooner after it is started. With ten installed programs on an emulated x86_64 PC, the saved list appeared in 0.83 seconds, down from 6.9 seconds.
- `apkg list`, `search`, `show`, `update`, `install` and `remove` take less time.
- PkgManager and `apkg install apkg` no longer offer an apkg that is not newer than the one already in use, for example on a snapshot or a distribution that includes it. A newer version is offered as before.
- On a system that includes apkg, the command `apkg` starts a newer apkg installed with `apkg install apkg`. In 1.1.0 only PkgManager did.

## Changed

- The catalogue is downloaded compressed if the server supports it. AROS Packages does: a changed catalogue is about 150 KB instead of 750 KB. apkg checks the signature and SHA-256 after unpacking it.

## Installation and update

- **Standalone installations of apkg 1.1.0 or arospkg 0.8.8:** run `apkg self-update`, or use **About... > Update apkg** in PkgManager.
- **If your system includes apkg**, open PkgManager and install apkg from AROS Packages. On 1.1.0, use PkgManager if the Shell command fails.
- **New installation:** start the `.run` file for your system from its icon or a Shell, or unpack the `.zip`. Then double-click **Install** in the drawer `apkg-1.1.1`.

Checksums are in `SHA256SUMS`.

## Known limitations

- Installing and removing a program still takes longer than in arospkg 0.8: apkg checks the signed catalogue with the server and records each change so that it can be undone.
- On x86_64 ABIv11, use SFS for the package drawer. A FAT32 drawer can cause a misleading disk space error.
- System updates require a newer boot ISO.
- The limitations listed for [1.1.0](notes-1.1.0.md#known-limitations) still apply.
