<img src="release/icons/source/PkgManager-512.png" width="128" align="right" alt="PkgManager icon">

# arospkg

Find, install, update and remove AROS software from a window or the Shell.
**PkgManager** is the window; **apkg** is the Shell command. Both use
[AROS Packages](https://github.com/tomaszstaniak/arospkg-index), the shared
catalogue of AROS software, and the same installed applications.

This page describes **apkg 1.1.0** and PkgManager for:

- AROS x86_64 ABIv1 (mainline AROS on a PC, and the AROS Snapshots)
- AROS x86_64 ABIv11 (distributions)
- AROS Raspberry Pi AArch64 ABIv1

If you use arospkg 0.8, see [Coming from arospkg 0.8](#coming-from-arospkg-08).

## Which guide do I need?

| I want to | Guide |
|---|---|
| install programs on my AROS | [Install apkg](#install) |
| look up a command or a PkgManager function | [Using apkg and PkgManager](docs/guide/using.md) |
| add apkg to an AROS I build myself | [Add apkg to an existing AROS build](docs/add-apkg-to-your-aros.md) |
| make a distribution from a snapshot | [Build a distribution](https://github.com/tomaszstaniak/aros-snapshots/blob/main/kit/README.md#quick-start) |
| ship updates of my distribution | [Publish an update](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/publish-an-update.md) |
| get my program into AROS Packages | [Publish an application](docs/guide/aros-packages.md#quick-start) |
| run my own package repository | [Create a repository](https://github.com/tomaszstaniak/arospkg-index/blob/main/docs/create-a-repository.md) |

## Downloads

Choose the row for your system. The `.run` file unpacks itself on AROS; save
its icon in the same drawer if you want to start it by double-click. The ZIP
has the same content.

| System | Self-extracting | ZIP |
|---|---|---|
| AROS x86_64 ABIv1 | [.run](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run), [icon](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run.info) | [.zip](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-x86_64-abiv1-pc.zip) |
| AROS x86_64 ABIv11 | [.run](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-x86_64-abiv11-pc.run), [icon](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-x86_64-abiv11-pc.run.info) | [.zip](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-x86_64-abiv11-pc.zip) |
| AROS Raspberry Pi AArch64 ABIv1 | [.run](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-aarch64-abiv1-raspi.run), [icon](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-aarch64-abiv1-raspi.run.info) | [.zip](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-aarch64-abiv1-raspi.zip) |

[SHA256SUMS](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/SHA256SUMS)
· [Release notes](https://github.com/tomaszstaniak/arospkg/releases/tag/v1.1.0-r1)

The ABIv1 builds, for the PC and for the Raspberry Pi, need a nightly from
2026-11-24 or later.

**AROS Snapshots.** The PC snapshot `snapshot-20261213-ac8f8469-r2` and
later ones come with apkg and PkgManager set up. See
[AROS Snapshots](https://github.com/tomaszstaniak/aros-snapshots/releases)
and [using a snapshot](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/using-a-snapshot.md).

**i386 ABIv0** is no longer supported. The last release for it is
[0.7.8](https://github.com/tomaszstaniak/arospkg/releases/download/v0.7.8/arospkg-0.7.8.i386-aros-v0.zip).

## Install

On a snapshot that comes with apkg, skip this section: PkgManager is in
`SYS:Utilities` and `C:apkg` is ready.

1. Connect AROS to the network. AROS Packages is read over HTTPS.
2. Save the `.run` file and its `.run.info` icon in any drawer on AROS.
   Double-click it, or start it in a Shell in that drawer. For AROS x86_64
   ABIv1:

   ```text
   apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run
   ```

   It writes the drawer `apkg-1.1.0` next to itself. If the Shell says the
   file is not executable, type
   `Protect apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run +e` first. If you
   downloaded the ZIP, unpack it instead.
3. Double-click **Install** in the unpacked drawer, or in a Shell:

   ```text
   CD apkg-1.1.0
   Execute Install
   ```

4. Start PkgManager: double-click it in `SYS:Tools/PackageManager`.

If the installation succeeded, the last line Install shows starts with
`RESULT ok`, and the first line of `apkg --version` is `apkg 1.1.0`.

Install puts `apkg` in `C:` and PkgManager in `SYS:Tools/PackageManager`. It
sets up `SYS:Packages` for your applications, with AROS Packages as the
software source. Its log is `SYS:Tools/PackageManager/Install.log`. You can
run Install again at any time.

Two kinds of system are treated differently:

- **A system that apkg manages**, such as a snapshot that comes with apkg:
  `C:apkg` belongs to the system and is updated with it, so Install does not
  replace it. It adds PkgManager only if the system has none. To use a newer
  apkg there, type `apkg install apkg`.
- **A system with arospkg 0.8** (`SYS:Packages/db` exists): Install first asks
  whether to import its applications. If you answer no, it stops and
  arospkg 0.8 stays installed. See
  [Coming from arospkg 0.8](#coming-from-arospkg-08).

## Find and install a program

In PkgManager, type in the **Search** field or pick a category on the left.
**Install** at the end of a row installs the program; PkgManager shows
the plan and waits for you to confirm. **Details...** shows what a
program needs and whether it runs on this machine; for an installed
program it has **Open folder** and **Remove**. Each program is installed in
its own drawer in `SYS:Packages`, or [where you want it](#install-programs-elsewhere).

While an operation runs, you can go on browsing and choose **Install**,
**Update** or **Remove** for other programs. They are queued: the button says
**Waiting**, and clicking it removes the program from the queue. If a queued
operation needs other changes than the ones you confirmed, PkgManager shows the
plan and asks again. Closing the window clears the queue.

In a Shell:

```text
apkg update
apkg search image
apkg install eza
apkg list
apkg remove eza
```

`--dry-run` with `install`, `remove`, `upgrade` or `rollback` shows what the
command would do. `apkg --help` lists the commands.

The software source must be reachable when you install or update a program,
even if apkg still has the archive from an earlier download.

### Install programs elsewhere

Programs are installed in `SYS:Packages` by default. To use another volume,
here `Work:`:

```text
apkg install wordcraft --to Work:Text
apkg place wordcraft Work:Text
apkg place --category office Work:Office
apkg place --default Work:Programs
apkg place
```

The first line applies to one installation. The next three set the location for
a program, a category and everything else, in this order of precedence. The last
line lists the locations. In PkgManager, use **Package > Install in...** and
**Settings > Install locations...**. Installed programs are not moved, not even
by an upgrade. [More about locations](docs/guide/using.md#choose-the-drawer).

### Programs from AROS Archives

[AROS Archives](https://archives.arosworld.org) is a public archive of AROS
software. Its archives are not signed, so this source is off by default. Enable
it in **Settings > Preferences...**, or in a Shell:

```text
apkg sources enable "AROS Archives"
apkg update
```

[More about AROS Archives](docs/guide/using.md#programs-from-aros-archives).

## Update applications

PkgManager shows on its status line how many updates there are. The
**Updates** view lists them. **Update** on a row updates that program;
**Update all...** updates every application that has a newer version.
PkgManager shows the plan first and waits for you to confirm it. **Refresh** fetches
the catalogue again.

In a Shell, refresh the catalogue, see what is new, then update one program
or all of them:

```text
apkg update
apkg outdated
apkg upgrade eza
apkg upgrade --all
```

Your own files and changed settings stay when a program is updated. A running
program keeps using the old version until you restart it.

## Update the system

The system, with its own apkg and PkgManager, is updated from the boot ISO
of a newer snapshot or distribution release, not while AROS runs from it.
Start the newer ISO with the installed disk attached (here `DH0:`) and type
in a Shell:

```text
Execute S:apkg-update-system DH0:
```

Your files, settings, software sources and applications stay. This applies
to systems that apkg manages: snapshots that come with apkg, and
distributions built with the AROS Distribution Kit. For the details, and for
updating without a network, see
[using a snapshot](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/using-a-snapshot.md#updating-the-system).

On a system that apkg does not manage, update AROS as before.

## Update apkg and PkgManager

Type `apkg self-update` in a Shell, or open **Project > About...** in
PkgManager and choose **Update apkg**. Both programs are updated together.
[More about self-update](docs/self-update.md).

apkg 1.0 has no self-update: unpack the 1.1 archive and run **Install** once.

If apkg came with your system, `C:apkg` belongs to the system and changes only
with it. To use a newer apkg before the next system update, install it like
any other program: `apkg install apkg`. The system's apkg and PkgManager then
start whichever version is newer. If the system has apkg 1.0, see
[Updating apkg](docs/self-update.md#files-that-belong-to-the-aros-system).

## If something fails

- **A download fails or a source cannot be reached.** Check the network
  and try again. The last catalogue stays in use, so you can still browse it,
  and `rollback` and `remove` work without a network.
- **A program is in use.** apkg does not update or remove a program while
  one of its files is open. Close the program and try again. If none is
  running, restart AROS first. A running program does not always keep a file
  open, on ABIv11 in particular, so close it before you update or remove it.
- **An update was interrupted**, for example by a crash or a power cut.
  In a Shell: `apkg recover SYS:Packages`. It completes or undoes the
  interrupted change.
- **An updated program does not work.** `apkg rollback <name>`, or
  **Package > Roll back** in PkgManager, returns it to the version before the
  update. Other programs, your files and changed settings stay as they are.
- **A system update stops.** It says why, and the installed system is
  unchanged. If the system no longer starts, start the ISO and run
  `Execute S:apkg-repair-system DH0:`
  ([details](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/using-a-snapshot.md#when-the-system-does-not-start)).

When you [report a problem](https://github.com/tomaszstaniak/arospkg/issues),
include the output of `apkg --version --details` and, if you installed from
the archive, `SYS:Tools/PackageManager/Install.log`.

## Coming from arospkg 0.8

apkg 1.1 replaces arospkg 0.8 on all three systems, also when the volume is
FAT32. The commands are the same: `apkg install eza`, `apkg upgrade --all`.

Before apkg 1.1 can change the applications that arospkg 0.8 installed, it has
to import them. They stay in their drawers with their settings and icons, and
no application is downloaded again.

1. Update with `apkg self-update`, with **About > Check for a newer version >
   Update arospkg** in PkgManager, or with **Install** from the apkg 1.1
   archive.
2. Agree to the import when Install, PkgManager or the first Shell command
   that changes something asks. You can also start it yourself with
   `apkg import`.

Until the import, arospkg 0.8 keeps managing the applications. You can list,
search and check them and refresh the catalogue, but not change them.

**In scripts**, add `apkg import` before the first command that changes
something. Without it, such a command ends with exit code 5, also with
`--yes`. `apkg import` can be repeated: when there is nothing to import, it
says so and returns 0.

If the import is interrupted, for example by a power cut, run `apkg import`
again; it continues where it stopped.

To return to arospkg 0.8:

- If you used **Install**, start `Back-to-0.8` in `SYS:Tools/PackageManager`.
- If you updated with `apkg self-update` or from PkgManager, type
  `apkg migrate back SYS:Packages`, then restore the previous apkg and
  PkgManager as described in
  [Going back](docs/self-update.md#going-back).

Applications you installed, updated or removed since the import stay as they
are now. They are listed first, and you are asked to confirm.

Differences between the versions are in the
[release notes](release/notes-1.1.0.md).

## For application authors

Publish your program as a ZIP or LHA archive where you normally do, write
a short manifest beside it with `apkg-pack`, and submit the manifest to the
catalogue. You sign nothing and host only your archive. The same manifest
reaches apkg 1.x and, for applications,
[arospkg 0.8](https://github.com/tomaszstaniak/arospkg-index#two-catalogues-from-the-same-manifests).

- [Publish an existing archive in AROS Packages](docs/guide/aros-packages.md):
  a manifest beside a ZIP or LHA you already publish, and system packages.
- [Publishing guide](docs/guide/authoring.md): describe, check, pack and
  submit a built drawer with apkg-pack.
- [Test your package before you submit it](https://github.com/tomaszstaniak/arospkg-index/blob/main/docs/test-your-package.md).

Distribution maintainers: the AROS Distribution Kit and its documentation
are in [AROS Snapshots](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/for-distributions.md).

## Documentation

Start at [`docs/README.md`](docs/README.md):

- [using apkg and PkgManager](docs/guide/using.md): every command and window;
- [updating apkg](docs/self-update.md);
- [publishing your program](docs/guide/authoring.md);
- [an existing archive in AROS Packages](docs/guide/aros-packages.md);
- [archive layout and testing](docs/guide/packaging.md);
- [metadata reference](docs/guide/metadata.md): every field, and who
  checks it;
- [ARexx interface](docs/arexx.md);
- [building and versioning apkg 1.1](docs/engine.md);
- [release notes](https://github.com/tomaszstaniak/arospkg/releases).

## Layout

- `engine/`: apkg 1.1 and PkgManager ([details](docs/engine.md)).
- `src/`: arospkg 0.8: `libpkg/` (all the logic), `pkg/` (`apkg`),
  `pkgmanager/` (`PkgManager`).
- `tools/`: build and release scripts, and host scripts that import the
  AROS Archives catalogue, check archives, generate the index and sign the
  AROS Packages channels.
- `index/`: locally generated candidates, excluded from Git and the public catalogue.
  Approved manifests and the index are in arospkg-index.
- `tests/`: host unit tests, the scripts run on AROS, and pinned fixtures.
- `examples/arexx/`: ARexx scripts for PkgManager.
- `release/`: release notes, and the README, Install script and licences
  shipped in the release archives.

## Building

### apkg 1.1

`tools/build-apkg.sh` builds apkg 1.1 and PkgManager (`host`, `test`,
`aros-v1`, `aros-v11`, `raspi`, `pomaros`). What each target needs, and how a
release archive is made, is in
[building and versioning apkg 1.1](docs/engine.md#building).

### arospkg 0.8.x

You need an x86_64 AROS cross toolchain for ABIv11 (GCC 10.5 was used) and
the matching SDK with `libz.static.a`. The default build uses vendored
Mbed TLS 3.6.7 and jitterentropy 3.7.0. `TLS=openssl` selects an alternative
backend; the release archives use Mbed TLS.

```
TC=/path/to/toolchain SDK=/path/to/sdk sh src/build.sh       # apkg
TC=/path/to/toolchain SDK=/path/to/sdk sh src/build-gui.sh   # PkgManager
```

`src/build-gui-mainline.sh` and `src/build-gui-raspi.sh` build PkgManager
for mainline and the Pi. `tools/make-media.py` makes the pictures of a
package for the media drawer of a system image; it needs Python with Pillow.

`src/build-mainline.sh` and `src/build-raspi.sh` (native Raspberry Pi)
build other targets with their matching SDKs and toolchains.
`src/build-i386.sh` builds i386 ABIv0, which is no longer released. Mainline and the Pi build
use system `getentropy()`.

The 0.8.8 archives were made from the release commit with
`README=release/README sh tools/make-rc.sh 0.8.8`.
Despite its name, this script packages stable releases too; without
`TARGETS` it builds the four released targets and needs their toolchains.
`tools/make-release.sh` is the older packaging path, not the release recipe.

### Release notes and tests

The published release descriptions are kept in `release/notes-<version>.md`
([1.1.0](release/notes-1.1.0.md), [1.0.0](release/notes-1.0.0.md), [0.8.8](release/notes-0.8.8.md), [0.8.7](release/notes-0.8.7.md), [0.8.6](release/notes-0.8.6.md), [0.8.5](release/notes-0.8.5.md), [0.8.4](release/notes-0.8.4.md), [0.8.3](release/notes-0.8.3.md), [0.8.2](release/notes-0.8.2.md), [0.8.1](release/notes-0.8.1.md), [0.8.0](release/notes-0.8.0.md), [0.7.8](release/notes-0.7.8.md), [0.7.7](release/notes-0.7.7.md), [0.7.6](release/notes-0.7.6.md), [0.7.5](release/notes-0.7.5.md), [0.7.4](release/notes-0.7.4.md), [0.7.3](release/notes-0.7.3.md), [0.7.2](release/notes-0.7.2.md), [0.7.1](release/notes-0.7.1.md), [0.7.0](release/notes-0.7.0.md), [0.6.0](release/notes-0.6.0.md), [0.5.0](release/notes-0.5.0.md), [0.4.2](release/notes-0.4.2.md), [0.4.1](release/notes-0.4.1.md), [0.4.0](release/notes-0.4.0.md)). Update that file when adding
builds, then use it for the GitHub release notes.

`tests/run-host-tests.sh` runs the arospkg 0.8 unit tests on the host: ZIP,
LHA, SHA-256, the upgrade planner, the ARexx parser, the index generator,
the documentation examples and the links and command names in the
documentation (`tests/test_doc_links.py`). It needs a C compiler, Python 3
and `lha` (lhasa). `sh tools/build-apkg.sh test` runs the apkg 1.1 tests.

The tests on AROS (`tests/*.script`, `tests/arexx/`, `tests/show/`) run on
AROS under QEMU. The shell scripts that drive them were written for our
own test machines and will need adapting elsewhere.

## Licence

MIT, see [`LICENSE`](LICENSE). The engine in `engine/` is MIT too, by John
Knipper and Tomasz Staniak ([`engine/LICENSE`](engine/LICENSE)); each file
keeps its own copyright line. The apkg 1.1 archive includes the licences
for Mbed TLS, the Mozilla CA certificate list, zlib and zunekit's Linktext.
The arospkg 0.8.8 archives include those for Mbed TLS, jitterentropy
(except mainline), zlib and the AROS XTerm terminal-control client.
