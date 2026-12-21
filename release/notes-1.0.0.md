apkg 1.0.0 installs, updates and removes AROS software, with PkgManager for the desktop and `apkg` for the Shell. This release is for AROS x86_64 ABIv1: mainline AROS on a PC, and the AROS Snapshots.

## What apkg 1.0 does

- **Find and install programs** from AROS Packages, the shared catalogue of AROS software. PkgManager shows the catalogue, searches it and installs a program with **Install**; every change is shown first and waits for your confirmation.
- **Update applications.** **Update all...** updates every installed application that has a newer version and then says what was updated and what was not, with the reason. Your own files and changed settings are kept.
- **Update the system.** On a system that apkg manages, start AROS from the boot ISO of a newer snapshot or distribution release and run `Execute S:apkg-update-system DH0:`. Your files, settings, software sources and applications stay.
- **Recover.** An update interrupted by a crash or a power cut is finished by `apkg recover SYS:Packages`. `apkg rollback-last SYS:Packages <name>` undoes the latest change apkg made to the applications, such as the update of that program; after a later change to another program it says that it cannot.

## Changed since arospkg 0.8.8

- Packages and the catalogue are signed. apkg checks the signatures, and the size and SHA-256 of every download, before it changes a file.
- Several software sources. AROS Packages is set up for you; a distribution can add its own. In PkgManager, **Settings > Preferences...**, page **Software Sources**, lists them. If a source cannot be reached, its last checked catalogue stays in use.
- Add a repository by its address. In PkgManager, **Settings > Preferences > Add...** asks for one address and shows the repository's name, publisher and platform before you add it; in a Shell, `apkg source-add SYS:Packages https://example.org/myrepo`. Adding a source never trusts a new key: a repository your trust policy does not accept is refused and nothing changes. After **Refresh**, PkgManager says which sources were offline or refused.
- `apkg setup` sets up `SYS:Packages` with AROS Packages when it is not set up yet. When the drawer is not set up, PkgManager offers **Set up AROS Packages** at the start; with no sources it offers **Add AROS Packages** or **Add another source...**. It tells apart a damaged drawer, an unfinished operation and an arospkg 0.8 drawer, and says what to do.
- **System Updates** in PkgManager (**Settings > System Updates...**) shows the system's own update source: distribution, version, AROS build and update source, with **Check for updates**. Application sources are never used for system updates. On a system where apkg was installed with the standalone archive it says that apkg is used for applications only.
- System packages and system updates, for systems that apkg manages (AROS Snapshots and distributions made with the AROS Distribution Kit).
- The Shell commands are new. They name the drawer first, for example `apkg source-install SYS:Packages eza` or `apkg list SYS:Packages`. `apkg --help` lists them.
- `apkg --version` prints `apkg 1.0.0`; `apkg --version --details` adds the build and its contract. Please include the second in bug reports.

## Installation

- **AROS Snapshots:** the PC snapshot `snapshot-20261213-ac8f8469-r2` and later come with apkg and PkgManager set up, with nothing more to download. That snapshot is not published yet.
- **Mainline AROS on a PC (nightly from 2026-11-24 or later, or your own build of a mainline commit from then on):** download `apkg-1.0.0-r1-aros-x86_64-abiv1-pc.run` with its `.run.info` icon, or the `.zip` with the same content. Start the `.run` from its icon or a Shell; it unpacks the drawer `apkg-1.0.0` next to itself, without any unzip tool. Then double-click **Install** in that drawer, or run `Execute Install` there. Install puts `C:apkg`, PkgManager in `SYS:Tools/PackageManager`, and AROS Packages as the source of `SYS:Packages`.
- Install does not replace a `C:apkg` that belongs to a system apkg manages, and changes nothing on a system with arospkg 0.8 (`SYS:Packages/db`). Its log is `SYS:Tools/PackageManager/Install.log`.

Checksums are in `SHA256SUMS`. If you build AROS yourself and want apkg in your own ISO or system updates from your own channel, see [Add apkg to an AROS you build yourself](https://github.com/tomaszstaniak/arospkg/blob/main/docs/add-apkg-to-your-aros.md).

## arospkg 0.8.8

arospkg 0.8.8 stays the release for ABIv11 distributions such as AROS One, and for the other targets it supports today. Its `apkg self-update` and its catalogue keep working. apkg 1.0 does not take over an arospkg 0.8 installation.

## Known limitations

- System updates come from a newer boot ISO; there is no in-place update of the running system.
- PkgManager and the standalone archive are for x86_64 ABIv1. On the Raspberry Pi apkg runs, and PkgManager is built but not yet tested on hardware. On ABIv11, use arospkg 0.8.8.
- An application that needs a system extension, for example a Zune class, is not installed together with it.
- Renaming the volume that holds a managed system makes system updates refuse until the old name is back ([renamed volumes](https://github.com/tomaszstaniak/arospkg/blob/main/engine/docs/fusion/system-staging.md#renamed-volumes)).
- Application archives come from their authors' sites. One that moves or disappears cannot be installed until the catalogue is fixed.
- PkgManager offers **Roll back** for every installed application, but only the latest change apkg made to the applications can be undone. For any other application it says why it cannot and changes nothing.
- The history of changes in `SYS:Packages` grows with every operation; there is no automatic clean-up yet.
