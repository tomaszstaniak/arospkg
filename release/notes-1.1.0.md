apkg installs, updates and removes AROS software from the Shell; PkgManager does the same in a window. apkg 1.1.0 replaces arospkg 0.8 and apkg 1.0 on:

- AROS x86_64 ABIv1
- AROS x86_64 ABIv11
- AROS Raspberry Pi AArch64 ABIv1

The ABIv1 builds, for the PC and for the Raspberry Pi, need a nightly from 2026-11-24 or later.

## New since arospkg 0.8.8

- **Signed packages.** The packages in AROS Packages are signed. apkg checks the signature, size and SHA-256 of each one before it changes a file.
- **Several software sources.** AROS Packages is set up by default. Add others in **Settings > Preferences...**.
- **AROS Archives.** Programs from [archives.arosworld.org](https://archives.arosworld.org) can be searched, installed, downloaded and extracted. This source is off by default. Its archives are not signed, so each installation and update is confirmed separately.
- **Testing and Experimental releases.** Authors can mark a release as Testing or Experimental. It is installed only on request, with `--testing` or `--experimental` in the Shell.
- **Install locations.** `apkg install wordcraft --to Work:Text` selects the drawer for one installation; `apkg place` sets it for a program, a category or everything. In PkgManager, use **Package > Install in...**.
- **Queue.** PkgManager accepts further operations while one is running.
- **Upgrade with an open Shell.** A Shell or an assign that uses the drawer of a program no longer prevents its upgrade or rollback, and stays valid afterwards. If a file in the drawer is open, that program is refused and `apkg upgrade --all` continues with the others.
- **File names beyond ASCII** are kept, in UTF-8 and in the older Amiga encodings. If a volume cannot store a name, apkg reports it before it changes anything.
- **ARexx.** New commands: `SOURCES`, `SOURCE`, `DOWNLOAD`, `EXTRACT` and `INSTALL name TO drawer`.

## What changes for arospkg 0.8 users

- **Import.** Applications installed by arospkg 0.8 must be imported before apkg 1.1 can change them. Install, PkgManager and the first Shell command that changes something ask for your consent. The applications stay in their drawers with their settings and icons, and none is downloaded again. Until the import, arospkg 0.8 keeps managing them.
- **Scripts must import first.** Add `apkg import` before the first command that changes something. Without it, such a command ends with exit code 5, also with `--yes`. `apkg import` can be repeated; when there is nothing to import, it returns 0.
- **Installing needs the software source.** arospkg 0.8 could install from a saved archive without a network. apkg 1.1 must reach the source to install or upgrade, even if the archive is saved. `apkg rollback` works without a network.
- **`apkg update`** ends with exit code 10 if no software source can be reached, and with 0 if at least one answered. The last catalogue stays in use.
- **`apkg info` in scripts.** For packages installed by apkg 1.1, its JSON output has other fields than in 0.8. `icon` has only `state` and `sha256`, and `previous`, which named files of the old store, is missing.

The other commands and options of 0.8.8 work as before.

To return to arospkg 0.8 after **Install**, run `Back-to-0.8` in `SYS:Tools/PackageManager`. After `apkg self-update`, or an update from PkgManager, follow [Going back](https://github.com/tomaszstaniak/arospkg/blob/main/docs/self-update.md#going-back). Applications you changed since the import are listed first and stay as they are.

## New since apkg 1.0

- Builds for AROS x86_64 ABIv11 and AROS Raspberry Pi AArch64 ABIv1.
- Short commands such as `apkg install eza`. `apkg source-install SYS:Packages eza` still works.
- `apkg self-update`, and **Update apkg** in PkgManager's About window.
- **Roll back** restores the previous version of one application, regardless of later changes to others.
- Rows in PkgManager have a **Run** button, and the page of an application gives the reason when it cannot be installed.
- `apkg prune` removes stored files that are no longer needed and keeps the previous version of each application.
- On a system that includes apkg, `apkg install apkg` installs a newer version before the next system update. If the system has apkg 1.0, the command is `apkg source-install SYS:Packages apkg --yes`, and the new version is started from `SYS:Packages/apkg/apkg-1.1.0`.

AROS Archives, Testing and Experimental releases, install locations and the queue, described above, are new here too.

## Installation and update

- **New installation:** start the `.run` file for your system from its icon or a Shell, or unpack the `.zip`. Then double-click **Install** in the drawer `apkg-1.1.0`.
- **From arospkg 0.8:** run `apkg self-update`, or use **About > Check for a newer version > Update arospkg** in PkgManager.
- **From apkg 1.0:** unpack the archive for your system and run **Install** once. Later updates use `apkg self-update` or **About... > Update apkg**.

Checksums are in `SHA256SUMS`.

## Known limitations

- System updates require a newer boot ISO.
- An application on a volume that is not available is listed, but cannot be updated or removed until the volume is mounted.
- Archives from AROS Archives that have their own installer, or files for system drawers, cannot be installed by apkg. `apkg extract` extracts them, so that you can follow their own instructions.
- FAT volumes store no protection bits or comments, so `apkg verify` does not report changes to them there.
- apkg does not install system libraries, commands or fonts that a program requires. `apkg show` lists what is missing.
