<img src="release/icons/source/PkgManager-512.png" width="128" align="right" alt="PkgManager icon">

# arospkg

Find, install, update and remove AROS software from a window or the Shell.
**PkgManager** is the window; **apkg** is the Shell command. Both read
[AROS Packages](https://github.com/tomaszstaniak/arospkg-index), the shared
catalogue of AROS software, and install into the same drawer.

This page describes **apkg 1.0.0** and PkgManager for AROS x86_64 ABIv1
(mainline AROS on a PC, and the AROS Snapshots). On ABIv11 distributions
such as AROS One, and on the Raspberry Pi, keep using **arospkg 0.8.8**;
see [Coming from arospkg 0.8](#coming-from-arospkg-08).

## Which guide do I need?

| I want to | Guide |
|---|---|
| install programs on my AROS | [Install apkg](#install) |
| add apkg to an AROS I build myself | [Add apkg to an existing AROS build](docs/add-apkg-to-your-aros.md) |
| make a distribution from a snapshot | [Build a distribution](https://github.com/tomaszstaniak/aros-snapshots/blob/main/kit/README.md#quick-start) |
| ship updates of my distribution | [Publish an update](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/publish-an-update.md) |
| get my program into AROS Packages | [Publish an application](docs/guide/aros-packages.md#quick-start) |
| run my own package repository | [Create a repository](https://github.com/tomaszstaniak/arospkg-index/blob/main/docs/create-a-repository.md) |

Each guide starts with a short quick start; the details follow it.

## Downloads

**AROS x86_64 ABIv1 (mainline AROS on a PC): apkg 1.0.0 with PkgManager**

- [apkg-1.0.0-r4-aros-x86_64-abiv1-pc.run](https://github.com/tomaszstaniak/arospkg/releases/download/v1.0.0-r4/apkg-1.0.0-r4-aros-x86_64-abiv1-pc.run)
  and its icon
  [apkg-1.0.0-r4-aros-x86_64-abiv1-pc.run.info](https://github.com/tomaszstaniak/arospkg/releases/download/v1.0.0-r4/apkg-1.0.0-r4-aros-x86_64-abiv1-pc.run.info):
  one file that unpacks itself on AROS. You need no unzip tool.
- [apkg-1.0.0-r4-aros-x86_64-abiv1-pc.zip](https://github.com/tomaszstaniak/arospkg/releases/download/v1.0.0-r4/apkg-1.0.0-r4-aros-x86_64-abiv1-pc.zip):
  the same files as a ZIP, if you unpack on another computer or have an
  unarchiver on AROS.
- [SHA256SUMS](https://github.com/tomaszstaniak/arospkg/releases/download/v1.0.0-r4/SHA256SUMS)
  · [Release notes](https://github.com/tomaszstaniak/arospkg/releases/tag/v1.0.0-r4)

It runs on a mainline nightly from 2026-11-24 or later.

**AROS Snapshots.** The PC snapshot `snapshot-20261213-ac8f8469-r2` and
later ones come with apkg and PkgManager already set up. Install the
snapshot and there is nothing more to download. See
[AROS Snapshots](https://github.com/tomaszstaniak/aros-snapshots/releases)
and [using a snapshot](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/using-a-snapshot.md).

**ABIv11 distributions and the Raspberry Pi: arospkg 0.8.8**

**[Download 0.8.8 for AROS (x86_64, ABIv11)](https://github.com/tomaszstaniak/arospkg/releases/download/v0.8.8/arospkg-0.8.8.x86_64-aros-v11.zip)**
· [Release notes](https://github.com/tomaszstaniak/arospkg/releases/tag/v0.8.8)
· [Raspberry Pi (experimental, nightly 2026-11-24 or later)](https://github.com/tomaszstaniak/arospkg/releases/download/v0.8.8/arospkg-0.8.8.aarch64-aros-raspi.zip)
· [Mainline x86_64 ABIv1](https://github.com/tomaszstaniak/arospkg/releases/download/v0.8.8/arospkg-0.8.8.x86_64-aros-v1.zip),
for systems that already use 0.8.8
· i386 ABIv0: no longer built; [0.7.8](https://github.com/tomaszstaniak/arospkg/releases/download/v0.7.8/arospkg-0.7.8.i386-aros-v0.zip) is the last release

How to install and use 0.8.8: [using arospkg 0.8.8](docs/guide/using.md).

## Install

On a snapshot that comes with apkg set up, skip this section: PkgManager
is in `SYS:Utilities` and `C:apkg` is ready.

1. Connect AROS to the network. AROS Packages is read over HTTPS.
2. Save the `.run` file, with its `.run.info` icon, in any drawer on AROS.
   Double-click it, or start it in a Shell in that drawer:

   ```text
   apkg-1.0.0-r4-aros-x86_64-abiv1-pc.run
   ```

   It checks itself and writes the drawer `apkg-1.0.0` next to itself. If
   the Shell says the file is not executable, type
   `Protect apkg-1.0.0-r4-aros-x86_64-abiv1-pc.run +e` first. With the ZIP,
   unpack it instead.
3. Double-click **Install** in the unpacked drawer, or in a Shell:

   ```text
   CD apkg-1.0.0
   Execute Install
   ```

4. Start PkgManager: double-click it in `SYS:Tools/PackageManager`.

To check: the last line Install shows starts with `RESULT ok`, and
`apkg --version` in a Shell says `apkg 1.0.0`.

Install puts `apkg` in `C:`, PkgManager in `SYS:Tools/PackageManager`, and
sets up `SYS:Packages` for your applications with AROS Packages as its
software source. You type no addresses or keys. What Install did is in
`SYS:Tools/PackageManager/Install.log`. Running it again is safe.

Install leaves two kinds of system alone:

- **A system that apkg manages**, such as a snapshot that comes with apkg
  set up: there `C:apkg` belongs to the system and is updated with it, so
  Install does not replace it. It adds PkgManager only if the system has
  none.
- **A system with arospkg 0.8** (`SYS:Packages/db` exists): from apkg 1.1,
  Install asks before it imports the applications. See
  [Coming from arospkg 0.8](#coming-from-arospkg-08). apkg 1.0.0 changes
  nothing there. Do not use both on the same `SYS:Packages`.

## Find and install a program

In PkgManager, type in the search field or pick a category on the left.
**Install** at the end of a row installs the program; PkgManager shows
what it will do and waits for you to confirm. **Details...** shows what a
program needs and whether it runs on this machine; for an installed
program it has **Open folder** and **Remove**. Installed programs go into
their own drawers in `SYS:Packages`, or [where you want them](#install-programs-elsewhere).

You can go on browsing while a program is installed, updated or removed. Choose
**Install**, **Update** or **Remove** for another one and it waits its turn: its
button says **Waiting**, and the status line shows how many wait. Click
**Waiting** to take it back. If a program turns out to need more than you agreed
to, PkgManager shows the plan and asks again. Closing the window drops what
waits.

In a Shell:

```text
apkg search image
apkg install eza
apkg list
apkg remove eza
```

`--dry-run` with a command that changes something shows what it would do.
`apkg --help` lists the commands.

### Install programs elsewhere

Programs go to `SYS:Packages` unless you say otherwise. `Work:` is an
example of another volume:

```text
apkg install wordcraft --to Work:Text
apkg place wordcraft Work:Text
apkg place --category office Work:Office
apkg place --default Work:Programs
apkg place
```

The first line is for this installation only. The next three are rules for a
program, for a category and for all others; the more exact rule goes first. The
last line shows them. In PkgManager, select the program and choose **Install in...**
from the **Package** menu; **Install locations...** in **Settings** shows what is
in use. A program that is installed stays where it is, also when
it is updated. [More about places](engine/docs/fusion/places.md).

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

Your own files and changed settings stay when a program is updated.

## Update the system

The system, with its own apkg and PkgManager, is updated from the boot ISO
of a newer snapshot or distribution release, not while AROS runs from it.
Start the newer ISO with the installed disk attached (here `DH0:`) and type
in a Shell:

```text
Execute S:apkg-update-system DH0:
```

Your files, settings, software sources and applications stay. This applies
to systems that apkg manages: snapshots that come with apkg set up, and
distributions built with the AROS Distribution Kit. The details, also
without a network: [using a snapshot](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/using-a-snapshot.md#updating-the-system).

On a system that apkg does not manage, update AROS as before.

## Update apkg and PkgManager

Type `apkg self-update` in a Shell, or open **About...** in PkgManager and choose
**Update apkg**. Both programs are updated together.

Where the system brought apkg, `C:apkg` belongs to the system and changes only
with it. To have a newer apkg before the next system update, install it like
any other program: `apkg install apkg`. The system's apkg and PkgManager then
start the newer one, until the system brings one that is newer still.

## If something fails

- **A download fails or a source cannot be reached.** Check the network
  and try again. PkgManager keeps showing what it last fetched from that
  source.
- **A file is in use.** Close the program that uses it and try again. If
  none is running, restart AROS first.
- **An update was interrupted**, for example by a crash or a power cut.
  In a Shell: `apkg recover SYS:Packages`. It finishes the interrupted
  change.
- **An updated program does not work.** `apkg rollback <name>`, or **Roll
  back** in PkgManager, returns it to the version before the update. Other
  programs, your files and changed settings stay as they are.
- **A system update stops.** It stops before it changes anything, and
  says why. If the system no longer starts, start the ISO and run
  `Execute S:apkg-repair-system DH0:`
  ([details](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/using-a-snapshot.md#when-the-system-does-not-start)).

When you report a problem, include the output of
`apkg --version --details` and, for the standalone archive,
`SYS:Tools/PackageManager/Install.log`.
[Issues](https://github.com/tomaszstaniak/arospkg/issues).

## Coming from arospkg 0.8

apkg 1.1 replaces arospkg 0.8 on AROS x86_64 ABIv1, ABIv11 distributions and
the Raspberry Pi, also when the volume is FAT32. The commands are those of
arospkg 0.8: `apkg install eza`, `apkg upgrade --all`.

apkg 1.1 goes on managing your applications where they are. No program,
setting or icon is moved, and nothing is downloaded.

- `apkg self-update` of arospkg 0.8, its PkgManager and the Install script of
  this archive all lead there. The first change asks whether to import the
  applications. Listing and checking them asks nothing.
- **Not now** keeps arospkg 0.8 in charge of them until you choose Import, or
  type `apkg import`.
- After a power cut, repeat the command. It goes on from where it stopped.
- `apkg migrate back SYS:Packages`, or `Back-to-0.8` that Install puts in
  `SYS:Tools/PackageManager`, returns to arospkg 0.8. Your programs stay as they
  are now, so it lists what changed since the import and asks first.

A FAT volume keeps no protection bits and no file comments, so apkg does not
report them as changed there.

**Application authors** submit one manifest; it reaches both
[apkg 1.x and arospkg 0.8](https://github.com/tomaszstaniak/arospkg-index#two-catalogues-from-the-same-manifests).

## For application authors

Publish your program as a ZIP or LHA archive where you normally do, write
a short manifest beside it with `apkg-pack`, and submit the manifest to the
catalogue. You sign nothing and host only your archive.

- [Publish an existing archive in AROS Packages](docs/guide/aros-packages.md):
  a manifest beside a ZIP or LHA you already publish, and system packages,
  with apkg-pack 0.3.0.
- [Publishing guide](docs/guide/authoring.md): describe, check, pack and
  submit a built drawer with apkg-pack.
- [Test your package before you submit it](https://github.com/tomaszstaniak/arospkg-index/blob/main/docs/test-your-package.md).

Distribution maintainers: the AROS Distribution Kit and its documentation
are in [AROS Snapshots](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/for-distributions.md).

## Documentation

Start at [`docs/README.md`](docs/README.md):

- [using arospkg 0.8.8](docs/guide/using.md): install, open, update,
  remove with the 0.8.8 commands;
- [publishing your program](docs/guide/authoring.md);
- [an existing archive in AROS Packages](docs/guide/aros-packages.md);
- [archive layout and testing](docs/guide/packaging.md);
- [metadata reference](docs/guide/metadata.md): every field, and who
  checks it;
- [ARexx interface](docs/arexx.md);
- [building and versioning apkg 1.0](docs/engine.md);
- [release notes](https://github.com/tomaszstaniak/arospkg/releases).

## Layout

- `engine/`: apkg 1.0 and PkgManager 1.0 ([details](docs/engine.md)).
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

### apkg 1.0

`tools/build-apkg.sh` builds apkg 1.0 and PkgManager (`host`, `test`,
`aros-v1`, `raspi`, `pomaros`). What each target needs, and how a release
archive is made, is in [building and versioning apkg 1.0](docs/engine.md#building).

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
build other targets (`src/build-i386.sh` still builds i386 ABIv0, which
is no longer released)
with their matching SDKs and toolchains. Mainline and the Pi build
use system `getentropy()`. Check the release notes for each target's
test coverage.

The 0.8.8 archives were made from the release commit with
`README=release/README sh tools/make-rc.sh 0.8.8`.
Despite its name, this script packages stable releases too; without
`TARGETS` it builds the four released targets and needs their toolchains.
`tools/make-release.sh` is the older packaging path, not the release recipe.

### Release notes and tests

The published release descriptions are kept in `release/notes-<version>.md`
([1.0.0](release/notes-1.0.0.md), [0.8.8](release/notes-0.8.8.md), [0.8.7](release/notes-0.8.7.md), [0.8.6](release/notes-0.8.6.md), [0.8.5](release/notes-0.8.5.md), [0.8.4](release/notes-0.8.4.md), [0.8.3](release/notes-0.8.3.md), [0.8.2](release/notes-0.8.2.md), [0.8.1](release/notes-0.8.1.md), [0.8.0](release/notes-0.8.0.md), [0.7.8](release/notes-0.7.8.md), [0.7.7](release/notes-0.7.7.md), [0.7.6](release/notes-0.7.6.md), [0.7.5](release/notes-0.7.5.md), [0.7.4](release/notes-0.7.4.md), [0.7.3](release/notes-0.7.3.md), [0.7.2](release/notes-0.7.2.md), [0.7.1](release/notes-0.7.1.md), [0.7.0](release/notes-0.7.0.md), [0.6.0](release/notes-0.6.0.md), [0.5.0](release/notes-0.5.0.md), [0.4.2](release/notes-0.4.2.md), [0.4.1](release/notes-0.4.1.md), [0.4.0](release/notes-0.4.0.md)). Update that file when adding
builds, then use it for the GitHub release notes.

`tests/run-host-tests.sh` runs the arospkg 0.8 unit tests on the host: ZIP,
LHA, SHA-256, the upgrade planner, the ARexx parser, the index generator,
the documentation examples and the links and command names in the
documentation (`tests/test_doc_links.py`). It needs a C compiler, Python 3
and `lha` (lhasa). `sh tools/build-apkg.sh test` runs the apkg 1.0 tests.

The tests on AROS (`tests/*.script`, `tests/arexx/`, `tests/show/`) run on
AROS One under QEMU. The shell scripts that drive them were written for our
own test machines and will need adapting elsewhere. Test coverage is
summarised in the release notes.

## Licence

MIT, see [`LICENSE`](LICENSE). The engine in `engine/` is MIT too, by John
Knipper and Tomasz Staniak ([`engine/LICENSE`](engine/LICENSE)); each file
keeps its own copyright line. The apkg 1.0 archive includes the licences
for Mbed TLS, the Mozilla CA certificate list, zlib and zunekit's Linktext.
The arospkg 0.8.8 archives include those for Mbed TLS, jitterentropy
(except mainline), zlib and the AROS XTerm terminal-control client.
