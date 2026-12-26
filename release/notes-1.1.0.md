apkg 1.1.0 replaces arospkg 0.8 and apkg 1.0 on ABIv11 distributions, mainline x86_64 ABIv1 and the Raspberry Pi.

## Changed since arospkg 0.8.8

- **Import of existing applications.** The first command that changes something asks whether to import the applications installed by arospkg 0.8. They stay in their drawers with their settings and icons, and nothing is downloaded. After **Not now**, arospkg 0.8 keeps managing them. `apkg migrate back SYS:Packages` reverses the import; it lists later changes first.
- **Signed packages.** apkg checks the signature, size and SHA-256 of each package before it changes a file.
- **Several software sources.** AROS Packages is set up by default. Add others in **Settings > Preferences...**.
- **AROS Archives.** Programs from archives.arosworld.org can be searched, installed, downloaded and extracted. The source is disabled by default. Its archives are not signed, so each installation and update is confirmed separately.
- **Testing and Experimental releases.** Authors can mark a release as Testing or Experimental. It is shown as such and installed only on request, with `--testing` or `--experimental` in the Shell.
- **Install locations.** `apkg install wordcraft --to Work:Text` selects the drawer for one installation; `apkg place` sets it for a program, a category or everything. In PkgManager, use **Package > Install in...**.
- **Queue.** PkgManager accepts further operations while one is running.
- **Update all** continues with the other applications if one update fails, and lists the results at the end.
- **File names beyond ASCII** are kept in UTF-8 and in the older Amiga encodings. If a volume cannot store a name, apkg reports it before changing anything.
- Commands, JSON output, exit codes and the ARexx port are compatible with arospkg 0.8.8. The ARexx port has the new commands `SOURCES`, `SOURCE`, `DOWNLOAD` and `EXTRACT`, and `INSTALL name TO drawer`.

## Changed since apkg 1.0

- Short commands such as `apkg install eza` are available again. `apkg source-install SYS:Packages eza` still works.
- **Roll back** restores the previous version of one application, regardless of later changes to others.
- Rows in PkgManager have a **Run** button, and the page of an application gives the reason when it cannot be installed.
- `apkg prune` removes old history and keeps the previous version of each application.
- On a system that includes apkg, `apkg install apkg` installs a newer version before the next system update.

## Updating

- **From arospkg 0.8.x:** close PkgManager and run `apkg self-update`, or use **About > Check for a newer version > Update arospkg**.
- **From apkg 1.0:** unpack the archive for your system and run **Install** once. Later updates use `apkg self-update` or **About... > Update apkg**.
- **New installation:** unpack the archive for your system and double-click **Install**.

Checksums are in `SHA256SUMS`.

## Known limitations

- System updates require a newer boot ISO.
- FAT volumes store no protection bits or comments, so apkg does not report changes to them there.
- An application on a volume that is not available is listed, but cannot be updated or removed until the volume is mounted.
- Archives from AROS Archives that have their own installer, or files for system drawers, can only be downloaded or extracted.
