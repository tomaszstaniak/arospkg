# arospkg

Find, install and remove AROS software from a window or the Shell.
**PkgManager** is the graphical interface; **apkg** is the command-line tool.
Both use the same catalogue and installed packages.

This page describes the stable release, **arospkg 0.8.8**. The next
version, apkg 0.9, is in development as a common engine shared with pkg;
see [apkg 0.9: where it stands](#apkg-09-where-it-stands).

## Downloads

**[Download 0.8.8 for AROS (x86_64, ABIv11)](https://github.com/tomaszstaniak/arospkg/releases/download/v0.8.8/arospkg-0.8.8.x86_64-aros-v11.zip)**
· [Release notes](https://github.com/tomaszstaniak/arospkg/releases/tag/v0.8.8)
· [Mainline x86_64 ABIv1 (experimental, nightly 2026-11-24 or later)](https://github.com/tomaszstaniak/arospkg/releases/download/v0.8.8/arospkg-0.8.8.x86_64-aros-v1.zip)
· [Raspberry Pi (experimental, nightly 2026-11-24 or later)](https://github.com/tomaszstaniak/arospkg/releases/download/v0.8.8/arospkg-0.8.8.aarch64-aros-raspi.zip)
· i386 ABIv0: no longer built; [0.7.8](https://github.com/tomaszstaniak/arospkg/releases/download/v0.7.8/arospkg-0.7.8.i386-aros-v0.zip) is the last release

Since 0.7, `apkg self-update` and **About** > **Update arospkg** in PkgManager update apkg and PkgManager together, to the same release, wherever arospkg is installed: an unpacked drawer, the package `arospkg`, or a copy such as `C:apkg`. Everything is checked before a file is replaced, and an interrupted update is finished or undone on the next run. On 0.4.x to 0.6.0, run `apkg self-update` twice: the first run updates apkg, the second PkgManager ([details](docs/self-update.md#from-060-and-earlier)).

[Updating from PkgManager (0.7.1)](docs/screenshots/0.7.1/README.md) ·
[Screenshots of 0.5.0 on AROS One](docs/screenshots/0.5.0/README.md) ·
[0.4.2 screenshots](docs/screenshots/0.4.2/README.md).

The mainline and Raspberry Pi archives include apkg and PkgManager too.

## Install

1. Download and unpack the ZIP for **your CPU and ABI**. If upgrading, close PkgManager
   and wait for any apkg operation to finish.
2. Open a Shell and use `CD` to enter the unpacked drawer.
3. Run these commands to put `apkg` on the command path and
   fetch the software catalogue:

```text
Copy apkg C:
apkg --version
apkg update
```

On an AROS mainline nightly from 20261210 on, `C:apkg` is already apkg 0.9,
the system's own, and `Copy apkg C:` replaces it with 0.8.8. Check with
`apkg --version` first: 0.9 says "apkg-fusion".

`apkg --version` should report the version and ABI of your chosen archive.
No compiler, Installer script or separate TLS libraries are needed.

Keep the extracted drawer somewhere permanent, not `RAM:`, if using
PkgManager (included in the ABIv11, mainline and Pi archives). Installing
packages requires a working network connection.

**Upgrading from 0.3.x?** Install 0.8.8 manually using the commands above.
Keep `SYS:Packages`; it contains your installed programs and package records.

## Use the graphical interface

From the extracted arospkg drawer, start:

```text
Run PkgManager
```

PkgManager fetches the catalogue by itself when there is none or it is
more than two weeks old; **Update index** above the list refreshes
it at any time. The left column has a search field and a list of views
(**All applications**, **Installed**, **Updates**, **New and updated**,
**Last refresh**) followed by the catalogue's categories. Each package in
the list has a button at the end of its row: **Install**, **Run** for an
installed package, or **Upgrade** when a newer version can be installed.

**Details...**, or a double click on a row, opens the package's page: what
it needs, how it starts, whether it runs on this machine, and for an
installed package **Open folder** (the default location is
`SYS:Packages/<id>/`) and **Remove**. **Verify** and **Roll back** are in
the Package menu. Run is offered for packages that say how they start; the
page says how, or why not.

The status line at the bottom shows when the catalogue was last updated
and whether installed programs have updates. The **Updates** view lists
them, with their number beside it; **Upgrade** shows the plan and waits
for your confirmation. **Upgrade all...** above the list does the same
for every update that can be installed, one package after the other. `Run PkgManager --updates` opens the window on that
list.

PkgManager shows a package's icon in the list and its screenshots on the
package's page when pictures for it are present. The public catalogue does
not publish pictures yet; a distribution can already put its own into
`SYS:Packages/media/` (see [using arospkg](docs/guide/using.md#pictures)).

![PkgManager: the list of applications, with Arca installed](docs/images/pkgmanager.png)

## Use the Shell

The commands in this section are those of arospkg 0.8.8. For example, find and install the Soliton card game:

```text
apkg search soliton
apkg show soliton
apkg install soliton
```

`show` displays the description, compatibility and requirements before
you download anything. After installation apkg prints where the program
is and the command that opens its drawer in Wanderer:

```text
apkg open soliton
```

| Command | What it does |
|---|---|
| `apkg update` | Refresh the available-software catalogue and say how many installed programs have updates; does not upgrade them. |
| `apkg outdated` | List installed programs with updates: installed and available version, and whether the update can be installed now. |
| `apkg search` | List available packages. Add a word to search. |
| `apkg list` | List installed packages. |
| `apkg verify soliton` | Check installed files against the package record. |
| `apkg remove soliton` | Remove the package, keeping locally changed files and files it did not install. |
| `apkg upgrade soliton` | Install a newer version or packaging revision, when available. |
| `apkg upgrade --all` | Show the plan, then upgrade every package that can be, one at a time, reporting each. |
| `apkg rollback soliton` | Return to the previous revision, if its archive is still cached. |
| `apkg run folio [file]` | Start an installed application as its package describes; `--check` says whether and how. |
| `apkg open soliton` | Open the package's drawer in Wanderer. |
| `apkg self-update` | Update apkg and its PkgManager to the latest stable release; `--check` only reports. |

`apkg self-update --check` checks for a newer stable release and
`apkg self-update` installs it, for apkg and the PkgManager of the same
installation; in PkgManager, **About** > **Update arospkg** does the same.
Previous files are kept as `.old`. Versions 0.4.x to 0.6.0 replace only
apkg: run `apkg self-update` a second time and the new apkg updates
PkgManager. See [Updating arospkg](docs/self-update.md).

Both interfaces use `SYS:Packages` by default. For another location, pass
the **same root to both**, every time:

```text
apkg --root Work:Packages update
apkg --root Work:Packages install soliton
Run PkgManager --root Work:Packages
```

This selects a separate package root; it does not move existing installs.

Use `apkg --help` for common commands and `apkg --help-all` for the full
list. `apkg --about` shows project and licence information; PkgManager has
**About...** in its Project menu.

### If a download fails

Check that the system has a working network connection and that
`ENV:SYS/Certificates/ca-bundle.crt` exists. Certificate checks are
required; do not disable them.
If `show` reports a CPU or ABI mismatch, choose a build for your system.

## For application authors

You build your program as usual. `apkg-pack` describes the built drawer
once, checks it and packs it into a ZIP that apkg installs. Upload the ZIP
where you normally publish, then submit its URL to the catalogue. With
apkg-pack 0.2.0, the current stable version:

```text
python3 apkg-pack.pyz init build/MyApp
python3 apkg-pack.pyz check build/MyApp
python3 apkg-pack.pyz build build/MyApp --output myapp-1.0.x86_64-aros-v11.zip
python3 apkg-pack.pyz submit <download-url> --pr
```

[Download apkg-pack.pyz](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.2.0/apkg-pack.pyz)
and run it with Python 3.11 or later on macOS, Linux or Windows; AROS
support is experimental. Your sources
can stay private, and packing needs no GitHub account or network. It packs,
it does not compile, and its checks do not test the program on AROS. Read
the [authoring guide](docs/guide/authoring.md).

Already publishing a ZIP or LHA archive, for example on AROS Archives or
Aminet? The public pre-release
[apkg-pack 0.3.0-rc2](https://github.com/tomaszstaniak/arospkg/releases/tag/apkg-pack-v0.3.0-rc2)
(file `apkg-pack-0.3.0-rc2.pyz`) checks a manifest kept beside that archive
and submits both, without repacking. It also handles system packages and
screenshots. See
[Publish an existing archive in AROS Packages](docs/guide/aros-packages.md).

## What it looks like

![apkg search and apkg show in an AROS Shell](docs/images/apkg-search-show.png)

Installing and removing a package from AROS Archives:

![apkg install, list and remove](docs/images/apkg-install-remove.png)

PkgManager does the same from a window, and shows the plan of an upgrade
or a rollback before it runs. The screenshots are from AROS One 1.3 under
QEMU, with the published catalogue.

## Documentation

Start at [`docs/README.md`](docs/README.md):

- [using arospkg](docs/guide/using.md): install, open, update, remove,
  in one page;
- [publishing your program](docs/guide/authoring.md): describe, check,
  pack and submit with `apkg-pack`;
- [an existing archive in AROS Packages](docs/guide/aros-packages.md): a
  manifest beside a ZIP you already publish, and system packages;
- [archive layout and testing](docs/guide/packaging.md): package structure, limits and runtime checks;
- [metadata reference](docs/guide/metadata.md): every field, and who
  checks it;
- [application folder format](docs/rfc/0002-application-folder.md): implemented schema 1, used by `apkg run`;
- [pictures in the catalogue](docs/rfc/0003-storefront-metadata.md): icons and screenshots of packages; implemented in the client, not yet published by the public catalogue;
- [ARexx interface](docs/arexx.md);
- [release notes](https://github.com/tomaszstaniak/arospkg/releases)
  for changes and known limitations.

<a id="integration-with-pkg"></a>
## apkg 0.9: where it stands

apkg 0.9 is the next version of apkg. It is the common engine of
[apkg-fusion](https://github.com/pomaros/apkg-fusion), which combines
arospkg with pkg and is developed together with pkg's author, Jonx (John
Knipper). It brings signed packages, package channels, system packages and
support for building distributions.

| Status | What |
|---|---|
| Stable | **arospkg 0.8.8** (apkg and PkgManager), released 2026-12-08, and **apkg-pack 0.2.0**. The guides in this repository describe them unless a section says otherwise. |
| Public pre-release | **[apkg-pack 0.3.0-rc2](https://github.com/tomaszstaniak/arospkg/releases/tag/apkg-pack-v0.3.0-rc2)**: a manifest beside an archive you already publish (or written from it with `init`), system packages, screenshots. |
| Public pre-release | **[AROS Distribution Kit 0.9.0-rc2](https://github.com/tomaszstaniak/aros-snapshots/releases/tag/kit-0.9.0-rc2)**, for distribution maintainers: apkg and PkgManager built from the apkg 0.9 candidate, with the scripts that build a distribution for x86_64 PCs. This is where maintainers get the 0.9 engine today. |
| In use | AROS mainline nightly snapshots carry `C:apkg`: those from 20261210 to 20261213 an earlier commit (20406a6); the next nightly will carry the kit's commit (d0e7329), none is published yet. |
| Live | **AROS Packages for apkg 0.9**: the branch [`channel`](https://github.com/tomaszstaniak/arospkg-index/tree/channel) of arospkg-index serves the signed 0.9 channel. The 0.8.x catalogue files on its `main` branch stay in place for arospkg 0.8.x. |
| Candidate, not published | **apkg 0.9.0-rc1**: the engine in [`engine/`](engine/) of this branch, imported from apkg-fusion `integration-0.9.0` (d0e7329) with its history. It has no tag and no download of its own yet; the release is tagged when both authors agree on it. See [the apkg 0.9 engine in arospkg](docs/engine-0.9.md). |
| Not available yet | PkgManager installing system packages; updating a running system to a newer distribution release (the kit updates from the boot ISO of the newer release); pictures in the public catalogue. |

apkg 0.9 commands name the package root first, for example
`apkg list ROOT`, `apkg verify ROOT NAME --strict` or `apkg prune ROOT`.
They are not the arospkg 0.8.8 commands shown above, which keep working
with the 0.8.x catalogue. Each guide says which version its examples are
for.

For the plan and the shared responsibilities, see the apkg-fusion
[integration plan](https://github.com/pomaros/apkg-fusion/blob/main/PLAN.md)
and [maintainer handoff](https://github.com/pomaros/apkg-fusion/blob/main/docs/fusion/maintainer-agreement.md).

## Layout

- `engine/`: the apkg 0.9 engine, apkg 0.9 and PkgManager 0.9
  ([details](docs/engine-0.9.md)).
- `src/`: `libpkg/` (all the logic), `pkg/` (`apkg`), `pkgmanager/`
  (`PkgManager`).
- `tools/`: host scripts that import the AROS Archives catalogue, check
  archives and generate the index.
- `index/`: locally generated candidates, excluded from Git and the public catalogue.
  Approved manifests and the index are in arospkg-index.
- `tests/`: host unit tests, the scripts run on AROS, and pinned fixtures.
- `examples/arexx/`: ARexx scripts for PkgManager.
- `release/`: the README and licences shipped in the release archive.

## Building

apkg 0.9 and PkgManager 0.9 are built with `tools/build-0.9.sh`
(`host`, `test`, `aros-v1`, `raspi`, `pomaros`); what each target needs is
in [the apkg 0.9 engine in arospkg](docs/engine-0.9.md#building). The rest
of this section is about arospkg 0.8.x.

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

The published release descriptions are kept in `release/notes-<version>.md`
([0.8.8](release/notes-0.8.8.md), [0.8.7](release/notes-0.8.7.md), [0.8.6](release/notes-0.8.6.md), [0.8.5](release/notes-0.8.5.md), [0.8.4](release/notes-0.8.4.md), [0.8.3](release/notes-0.8.3.md), [0.8.2](release/notes-0.8.2.md), [0.8.1](release/notes-0.8.1.md), [0.8.0](release/notes-0.8.0.md), [0.7.8](release/notes-0.7.8.md), [0.7.7](release/notes-0.7.7.md), [0.7.6](release/notes-0.7.6.md), [0.7.5](release/notes-0.7.5.md), [0.7.4](release/notes-0.7.4.md), [0.7.3](release/notes-0.7.3.md), [0.7.2](release/notes-0.7.2.md), [0.7.1](release/notes-0.7.1.md), [0.7.0](release/notes-0.7.0.md), [0.6.0](release/notes-0.6.0.md), [0.5.0](release/notes-0.5.0.md), [0.4.2](release/notes-0.4.2.md), [0.4.1](release/notes-0.4.1.md), [0.4.0](release/notes-0.4.0.md)). Update that file when adding
builds, then use it for the GitHub release notes.

`tests/run-host-tests.sh` runs the unit tests on the host: ZIP, LHA,
SHA-256, the upgrade planner, the ARexx parser, the index generator, the
documentation examples and the links and command names in the documentation
(`tests/test_doc_links.py`). It needs a C compiler, Python 3 and `lha` (lhasa).

The tests on AROS (`tests/*.script`, `tests/arexx/`, `tests/show/`) run on
AROS One under QEMU. The shell scripts that drive them were written for our
own test machines and will need adapting elsewhere. Test coverage is
summarised in the release notes. Historical run records remain available
in earlier Git revisions; local reports and work notes are not part of
the current public tree.

## Licence

MIT, see [`LICENSE`](LICENSE). The engine in `engine/` is MIT too, by John
Knipper and Tomasz Staniak ([`engine/LICENSE`](engine/LICENSE)); each file
keeps its own copyright line. The archives include the licences for
Mbed TLS, jitterentropy (except mainline), zlib and the AROS XTerm
terminal-control client.
