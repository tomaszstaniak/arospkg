# Updating apkg

`apkg self-update` updates apkg and PkgManager to the latest stable release. This page is for apkg 1.1 and arospkg 0.8; arospkg 0.8 is updated to apkg 1.1. apkg 1.0 has no self-update: run **Install** from the 1.1 archive once. If apkg came with your AROS system, see [Files that belong to the AROS system](#files-that-belong-to-the-aros-system).

In the Shell:

```
apkg self-update --check
apkg self-update
```

In PkgManager: **About...** in the Project menu, then **Update apkg**. In arospkg 0.8 it is **Check for a newer version**, then **Update arospkg** ([screenshots](screenshots/0.7.1/README.md)).

Nothing is downloaded when there is nothing to install: apkg answers `Up to date`, or `A newer version is installed` if your version is newer than the latest release. If apkg and PkgManager have different versions and one of them is newer than the release, or a version cannot be read, apkg changes nothing and says which files it found.

Both ways update apkg and the PkgManager of the same installation to the same release. Your applications, software sources and icons are kept. After an update from arospkg 0.8, your applications must be [imported](../README.md#coming-from-arospkg-08) before apkg 1.1 can change them.

arospkg 0.6.0 and earlier update apkg only; see [From 0.6.0 and earlier](#from-060-and-earlier).

## What is updated

What is replaced depends on the installation:

| Installation | What is updated |
|---|---|
| The release archive, unpacked into a drawer | `apkg`, `PkgManager`, `BUILD.txt` and `application.json` in that drawer, where they are |
| Installed by apkg as the package `arospkg` | the whole package, as with `apkg upgrade` |
| apkg copied elsewhere, such as `C:apkg` | that copy, together with the installation it belongs to |
| apkg on its own, without PkgManager | that apkg; no PkgManager is added |

A file the release does not contain is left as it is, with one exception: releases 0.5.0 to 0.7.8 shipped a `Demo` drawer beside PkgManager, which later releases neither contain nor read. The updated `apkg` and PkgManager delete it the first time one of them is started from that drawer, and only when it is that demonstration (it holds `storefront.json`); a drawer of the same name with other contents stays. Icons (`.info`) are never replaced in a drawer you unpacked; in an installed package, an icon you changed (its position or tool types) is kept.

The previous version stays: as `<file>.old` beside each replaced file, or for an installed package as its previous revision (`apkg rollback arospkg`).

## Files that belong to the AROS system

When apkg and PkgManager are part of an AROS system that apkg manages, they
are updated with the system. Self-update does not replace a file that belongs
to a system package, even if you recorded it as a copy of your own
installation. If the package records cannot be read, it refuses to run.

To use a newer apkg before the next system update, type
`apkg install apkg`, or install **apkg** in PkgManager. It is an ordinary
application in `SYS:Packages`, and the system's apkg and PkgManager start
whichever version is newer. `apkg upgrade apkg`, `rollback` and `remove`
work as for any other. After an update from PkgManager's own window, start
PkgManager again. `apkg --system <command>` runs the system's own apkg.

If the system's own version is apkg 1.0, type
`apkg source-install SYS:Packages apkg --yes` instead, and use the PkgManager
and `apkg` in `SYS:Packages/apkg/apkg-1.1.0`: apkg 1.0 does not start them itself. Once
apkg 1.1 has changed something in `SYS:Packages`, apkg 1.0 can no longer read
that drawer.

The self-update of arospkg 0.8 could replace the `C:apkg` of such a system.
`apkg self-update --repair` restores the system's file, provided that the saved
copy is identical to the file the system installed.

## Which installation an apkg belongs to

apkg started from a drawer with PkgManager in it belongs to that drawer. A copy elsewhere, usually `C:apkg`, belongs to the installation you choose; apkg records the choice in `ENVARC:arospkg/copies.json`. It does not search your disks for copies.

- If the copy is not recorded and apkg finds an installation (the package
  `arospkg` in `SYS:Packages`, or the drawer of a running PkgManager), it lists
  what it found and asks which one the copy belongs to, or none. In a script it
  stops and prints the options to use.
- `apkg self-update --drawer "<drawer>"` assigns the copy to that drawer.
- `apkg self-update --apkg-only` updates the copy on its own.
- With `--record` after either of them, apkg only records the choice. The
  Install script does this for `C:apkg` and the PkgManager it installs.
- If nothing is recorded and no installation is found, only the copy is
  updated, and apkg prints how to include PkgManager.

When you update from an installation's drawer, or from PkgManager, and `C:apkg` is not recorded with any installation, you are asked once whether it belongs to this one.

## In PkgManager

**Check for updates** shows the latest stable release and the versions of PkgManager, the apkg beside it and the copies that belong to it. If any of them is older than the release and none is newer, choose **Update apkg**. PkgManager then:

1. downloads and checks the release; the progress and **Cancel** are at the
   bottom of the main window;
2. shows what will be updated and that PkgManager will close and start
   again;
3. closes after you choose **Update**. apkg replaces the files and starts
   PkgManager again, from its icon if you started it that way, otherwise with
   the same options;
4. shows the result.

If PkgManager cannot be started again, a requester says so and states whether the update succeeded. Start it from its drawer. You can cancel at any point before you choose **Update**.

## What is checked

- The release is the latest **stable** release on
  https://github.com/tomaszstaniak/arospkg/releases (never a pre-release).
- The archive is the one for this CPU, ABI and system. A Raspberry Pi build
  takes only Raspberry Pi archives, and a hosted aarch64 build never takes
  them. If the release has none for your machine, `--check` says so.
- The archive must match the release's `SHA256SUMS`, and apkg and PkgManager
  must match the archive's `BUILD.txt` and be built for this machine.
  Everything is downloaded and checked before any file is replaced. These
  files come from the same release; releases are not signed.
- Every drawer that receives a file must be writable and have enough free
  space. This is checked before PkgManager closes.

## When it refuses

The update does not start if:

- an apkg or PkgManager operation is running in the package root (install,
  upgrade, rollback, refresh). Try again when it has finished;
- PkgManager is running from the installation a Shell update would replace.
  Close it, or update from its About window. With two PkgManager windows
  open, close the other one;
- an installed file is newer than the latest stable release;
- a previous backup (`<file>.old`) is protected from deletion;
- an earlier update did not finish; see
  [If an update was interrupted](#if-an-update-was-interrupted);
- the package `arospkg` changed while the update was downloading, for
  example because `apkg upgrade arospkg` ran meanwhile. Check again;
- the choice of installation for a copy cannot be recorded.

## Going back

If apkg 1.1 was put in place by **Install**, use `Back-to-0.8` in
`SYS:Tools/PackageManager` instead of this section.

Quit PkgManager first. If the applications of arospkg 0.8 have been imported,
return them to it before you restore the programs, because arospkg 0.8 cannot
read the new package list:

```
apkg migrate back SYS:Packages
```

If you installed, updated or removed applications since the import, the
command lists them and changes nothing until you add `--yes`. They stay as they
are in their drawers, and arospkg 0.8 does not know about those changes.

Then restore apkg and PkgManager.

**The package `arospkg`**, in `SYS:Packages/arospkg`:

```
apkg rollback arospkg
Copy SYS:Packages/arospkg/apkg C:
```

The second line is for a copy in `C:`, which is not part of the package.

**A drawer you unpacked, or a copy in `C:`.** Do this for each file the update
listed:

```
Delete "Work:arospkg/PkgManager"
Rename "Work:arospkg/PkgManager.old" "Work:arospkg/PkgManager"
```

`<file>.old` is the version before the last update. If it is missing or newer
than 0.8, unpack the arospkg 0.8.8 archive from the
[release page](https://github.com/tomaszstaniak/arospkg/releases/tag/v0.8.8)
and copy its files.

## If an update was interrupted

Before replacing anything, the update writes `ENVARC:arospkg/self-update.json` with the files and their checksums, and keeps each new file beside its target as `<file>.new`. If the machine stops halfway:

- the next `apkg self-update`, or `apkg self-update --recover`, finishes
  the update when every new file is still there, and otherwise puts the
  previous files back;
- PkgManager, when it starts, offers **Repair now**, which does the same and
  starts it again.

If the files on the disk allow neither, apkg changes nothing and prints which files to rename. If `arospkg` is installed as a package, the interrupted package operation is recovered first. If apkg then says that `SYS:Packages` is locked although nothing else is running, `apkg unlock` removes the lock.

## From 0.6.0 and earlier

These versions replace only the apkg you start; PkgManager is not touched by that first run. Run `apkg self-update` once more, and the new apkg updates PkgManager too. Started from the unpacked drawer, it finds PkgManager there. Started as `C:apkg`, it asks whether the copy belongs to the package `arospkg` when that is installed in the package root; otherwise name the drawer in that second run:

```
apkg self-update --drawer "Work:arospkg-0.6.0.x86_64-aros-v11"
```

arospkg 0.3.2 and earlier have no `self-update`: install a newer release by hand from its archive, as the README describes.

## Limits

- A resident apkg (`Resident`) is not updated; start it from its file.
- It needs the network and the certificate bundle, as downloads do.
- A PkgManager from 0.6.0 or earlier does not say where it runs from, so
  while one is open a Shell update refuses until it is closed.
