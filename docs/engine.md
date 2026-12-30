# apkg 1.1: sources, building and releases

For people who build apkg 1.1 and PkgManager, or cut a release of them.
apkg and PkgManager are built on one engine, written with Jonx (John
Knipper) as apkg-fusion and continued in this repository. This page describes
its sources, how to build and version them, which parts of arospkg 0.8.x
stay, and how to make a release.

## Where the engine came from

`engine/` is pomaros/apkg-fusion, branch `integration-0.9.0`, at commit
d0e7329, imported with its whole history by `git subtree add` (no squash);
[`engine/IMPORT.md`](../engine/IMPORT.md) records the import. Every
imported commit keeps its original hash, author and date, so a commit here
can be compared with the same commit in apkg-fusion.

- `git blame engine/<file>` names the original commits.
- `git log --full-history -- <path-before-import>` lists the history of a
  file as apkg-fusion had it, for example
  `git log --full-history -- src/apkg/main.c` for `engine/src/apkg/main.c`.
  A plain `git log -- engine/<file>` stops at the import.

New work on the engine happens here.

## Licences and authors

- arospkg: MIT, Copyright (c) 2026 Tomasz Staniak ([`LICENSE`](../LICENSE)).
- `engine/`: MIT, Copyright (c) 2026 John Knipper and Tomasz Staniak
  ([`engine/LICENSE`](../engine/LICENSE)). Each file keeps its own
  `SPDX-License-Identifier` and copyright line; a new file carries the MIT
  identifier and its author's copyright.
- Third-party code keeps its licence beside it: Mbed TLS, bzip2 and the CA
  certificates in `engine/third_party/`, and in the inherited client
  `engine/components/arospkg/third_party/` (Mbed TLS, jitterentropy,
  zunekit). The release archive carries every licence it needs.

## Source layout

| Path | What it is |
|---|---|
| `engine/src/apkg/`, `engine/include/` | The common engine: roots, signed packages and channels, policies, plans, transactions, recovery, staging, system packages. Built into `apkg` and linked into PkgManager. |
| `engine/include/apkg_release.h` | The release number of apkg and PkgManager (one place) and the build identity. |
| `engine/src/*.c` | Services the engine links: archives, cryptography, ownership, HTTP. Also the inherited pkg command line, kept as a regression baseline (`build/pkg`, `build/apkg-provisional`), not shipped. |
| `engine/components/arospkg/src/pkgmanager/` | PkgManager: the arospkg 0.8 window, built with `-DAPKG_FUSION` on the engine. |
| `engine/components/arospkg/src/libpkg/`, `src/tls/` | The parts of the 0.8 library apkg and PkgManager still use (presentation, catalogue lists, starting programs, self-update, TLS for its downloads). |
| `engine/tools/apkg-build`, `apkg-channel`, `apkg-publish` | Host tools that build, sign and publish packages and channels. |
| `engine/portal/` | The optional publishing portal (a server; not part of AROS releases). |
| `release/apkg/` | The README, Install script and self-extracting program of the standalone archive. |
| `src/`, `tools/`, `tests/`, `docs/` (top level) | arospkg 0.8.x, the catalogue tools and the release scripts. |

`engine/components/arospkg/` is a copy of arospkg taken into apkg-fusion and
changed there. Its `tools/` are older than the top-level `tools/`: the
catalogue is always built with the top-level tools. Merging the two copies
of the PkgManager sources is follow-up work.

## What stays from arospkg 0.8.x, and why

| Part | Stays because |
|---|---|
| The 0.8 client: `src/libpkg`, `src/pkg`, `src/pkgmanager`, `src/build*.sh`, `tools/make-rc.sh` | Users who have not updated, or who go back with `apkg migrate back`, run it. A fix for them is a 0.8.x release. |
| `apkg self-update` of 0.8 and the release archives it reads | 0.8 installations update themselves from the latest GitHub release of this repository (`arospkg-*.zip` in its `SHA256SUMS`). |
| The 0.8 catalogue: `tools/mkindex.py`, `catalogue*.py`, `publish_index.py`, `publish_github.py`, index v1, v2 and v3 | arospkg-index builds the 0.8 catalogue (its `main` branch) with these tools; its workflows pin them by commit (`TOOLS_REF`). |
| The channel tools: `tools/mkchannel.py`, `publish_channel.py`, `package_check.py`, `review.py` | They sign the AROS Packages channels (arospkg-index, branch `channel`) from the same manifests. |
| `tools/apkg-pack` | Authors check and submit manifests with it; it serves both catalogues. Released on its own (`apkg-pack-v*`). |

## What the engine replaces

| arospkg 0.8 | apkg 1.1 |
|---|---|
| `apkg` 0.8 (`src/pkg`) and its registry in `SYS:Packages/db` | `apkg` 1.1: the everyday commands of 0.8 with the same words, output and exit codes (`engine/src/apkg/classic.c`), on roots with `.apkg` state, signed packages, transactions and recovery (`main.c`). A root of 0.8 can be read as it is. `apkg import` imports it in place, after the user agrees; `apkg migrate back` reverses the import. |
| The 0.8 index (`index.json`) | Signed channels under trust policies. An index file or address can still be given as a source. |
| Install and upgrade logic in `src/libpkg` | The engine's plans; PkgManager calls the engine through its worker. |
| No system packages | `aros-base` and other system packages, system update and repair from a boot medium. |

## Building

One entry for every target, [`tools/build-apkg.sh`](../tools/build-apkg.sh):

```sh
sh tools/build-apkg.sh host       # engine/build/apkg, for the host tools
sh tools/build-apkg.sh test       # the engine's host test suites
AROS_V1_TC=... AROS_V1_SDK=... sh tools/build-apkg.sh aros-v1   # x86_64 ABIv1
AROS_V1_TC=... AROS_V1_SDK=... sh tools/build-apkg.sh aros-v11  # x86_64 ABIv11
AROS_V1_SDK=... AROS_CC=... AROS_AR=... sh tools/build-apkg.sh raspi
APKG_AROS_SDK=... APKG_AROS_TOOLS=... APKG_AROS_HOST_TOOLS=... sh tools/build-apkg.sh pomaros
```

- `aros-v1` writes `apkg` and `PkgManager` into `build/apkg/x86_64-aros-v1/`
  (the drawer name is older than the release; `OUT` sets another). It needs
  the x86_64-aros-gcc toolchain (GCC 10.5) and the SDK of a mainline nightly
  or snapshot from 2026-11-24 on; binaries built with it need a nightly from
  that day or later.
- `aros-v11` builds the same for x86_64 ABIv11 into
  `build/apkg/x86_64-aros-v11/`, with the ABIv11 toolchain and SDK in the
  same two variables.
- `raspi` builds the same for the Raspberry Pi (aarch64 ABIv1) with the
  Pi nightly's SDK and its clang toolchain.
- `pomaros` builds for PomAROS aarch64 with the AROS LLVM toolchain (clang
  20, `bin/` and `lib/generic/`), a PomAROS SDK and a `collect-aros` built
  for the build host. The `collect-aros` inside the published PomAROS SDK
  names the directories of the machine that made it and does not link
  elsewhere.
- The host build needs a C99 compiler, make and zlib; the tests also need
  Python 3.11 or later and lhasa. `make -C engine test-apkg-fat` repeats the
  apkg suite on a modelled volume without object numbers, as on the FAT
  volume a Raspberry Pi boots from.

An AROS stack has no guard page, and the engine needs more than the usual
256 KiB. `apkg`, PkgManager and its worker thread run on 1 MB
(`PKG_STACK_WANT`, `APKG_STACK_BYTES`); a new thread that calls the engine
needs the same.

## Building arospkg 0.8.x

You need an x86_64 AROS cross toolchain for ABIv11 (GCC 10.5 was used) and
the matching SDK with `libz.static.a`. The default build uses vendored
Mbed TLS 3.6.7 and jitterentropy 3.7.0. `TLS=openssl` selects an alternative
backend; the release archives use Mbed TLS.

```sh
TC=/path/to/toolchain SDK=/path/to/sdk sh src/build.sh       # apkg
TC=/path/to/toolchain SDK=/path/to/sdk sh src/build-gui.sh   # PkgManager
```

`src/build-gui-mainline.sh` and `src/build-gui-raspi.sh` build PkgManager
for mainline and the Pi. `tools/make-media.py` makes the pictures of a
package for the media drawer of a system image; it needs Python with Pillow.

`src/build-mainline.sh` and `src/build-raspi.sh` (native Raspberry Pi)
build other targets with their matching SDKs and toolchains.
`src/build-i386.sh` builds i386 ABIv0, which is no longer released. Mainline
and the Pi build use system `getentropy()`.

The 0.8.8 archives were made from the release commit with
`README=release/README sh tools/make-rc.sh 0.8.8`, which packages both
release candidates and stable releases. Without `TARGETS`, it builds all four
released targets and needs their toolchains.

`tests/run-host-tests.sh` runs the arospkg 0.8 host unit tests (ZIP, LHA,
SHA-256, the upgrade planner, the ARexx parser, the index generator, the
documentation examples, and `tests/test_doc_links.py`). It needs a C compiler,
Python 3 and `lha` (lhasa).

## Release number and build identity

`APKG_RELEASE` in
[`engine/include/apkg_release.h`](../engine/include/apkg_release.h) is the
release number of apkg and PkgManager. It is the
only place that names it: a release raises it in one commit, and nothing
else changes it.

The build passes `PKG_BUILD_ID`: the short git commit of the sources for
the host Makefile and the x86_64 and Pi scripts, a hash of the sources for
the PomAROS script, `unknown` when none is passed. apkg prints:

```text
apkg --version
apkg 1.1.0
  abi     ...
  binary  ...
  source  <commit>

apkg --version --details
apkg 1.1.0 (build <id>, API contract 2)
```

`--version --details` prints one line with the build and the contract; ask for
it in bug reports. PkgManager shows the same release
and build in its About window and `$VER`. `apkg engine-info` gives the
release to the publishing portal as JSON.

## Making a release

1. Raise `APKG_RELEASE` in one commit, and write
   `release/notes-<version>.md`.
2. From that commit, with a clean tree, build `aros-v1`, `aros-v11` and
   `raspi` with `tools/build-apkg.sh`, and for each target the self-extracting
   program with
   `tools/build-apkg-sfx.sh engine <compiler> <sdk> <output>`.
3. Take `policy-apps.json` and `channels.json` from the `channel` branch of
   arospkg-index, and make one archive per target:

   ```sh
   python3 tools/make-apkg-archive.py --target x86_64-aros-v1-native \
       --apkg build/apkg/x86_64-aros-v1/apkg \
       --pkgmanager build/apkg/x86_64-aros-v1/PkgManager \
       --policy policy-apps.json --channels channels.json \
       --catalogue-commit <channel commit> --sfx <sfx program> \
       --revision 1 --out dist/
   ```

   It refuses programs not built from the current commit as `APKG_RELEASE`,
   and uncommitted changes in `engine/`, `release/`, `tools/`, `docs/` or
   `examples/`. It writes `apkg-<version>-r<N>-<suffix>.zip`, the `.run` and
   its `.run.info` icon, `SHA256SUMS` and `BUILD.json`. The same inputs give
   the same ZIP, byte for byte. Use a separate `--out` drawer for each target
   and join the `SHA256SUMS` files for the release.

   | `--target` | Suffix |
   |---|---|
   | `x86_64-aros-v1-native` | `aros-x86_64-abiv1-pc` |
   | `x86_64-aros-v11-native` | `aros-x86_64-abiv11-pc` |
   | `aarch64-aros-v1-raspi` | `aros-aarch64-abiv1-raspi` |
4. Make one update archive per target with `tools/make-update-archive.py`
   (`arospkg-<version>.<target>.zip`). `apkg self-update` and arospkg 0.8
   download these; their lines belong in the same `SHA256SUMS`.
5. Give AROS Packages the package named `apkg` of the same release. The
   system's apkg starts it when it is newer (see
   [Updating apkg](self-update.md#files-that-belong-to-the-aros-system)).
6. Publish them as a GitHub release with the tag `v<version>-r<N>`, and
   record the commit in the release notes. A rebuild of the same sources
   raises the revision (`-r2`), never the version.

Tags: apkg releases use `v<version>-r<N>`; arospkg 0.8.x keeps its
`v0.8.x` tags and apkg-pack its `apkg-pack-v*`.

**The release GitHub marks as latest is an update offer.** `apkg
self-update`, PkgManager and arospkg 0.8 read its `SHA256SUMS` and take the
`arospkg-<version>.<target>.zip` for their machine. Mark a release as latest
only when it has these archives for all three targets and the update from
0.8.8 has been tested on each. apkg 1.0 has none and must never be latest.

AROS Snapshots and the Distribution Kit build apkg from a commit of this
repository; see
[building apkg](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/building-apkg.md)
in AROS Snapshots.
