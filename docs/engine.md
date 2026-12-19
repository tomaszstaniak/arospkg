# The apkg 0.9 engine in arospkg

apkg 0.9 and PkgManager 0.9 are built on one engine, developed with Jonx
(John Knipper) as apkg-fusion. This repository is where that engine lives
from now on. This page says where its sources are, how they are built, which
parts of arospkg 0.8.x stay and which the engine replaces, and how releases
are cut.

The branch `engine-0.9` holds the integration until it is merged. Until then
`main` describes arospkg 0.8.8 and its catalogue tools, as before.

## Where the engine came from

`engine/` is pomaros/apkg-fusion, branch `integration-0.9.0`, at commit
d0e7329, imported with its whole history by `git subtree add` (no squash).
Every imported commit keeps its original hash, author and date, so a commit
here can be compared with the same commit in apkg-fusion.

- `git blame engine/<file>` names the original commits.
- `git log --full-history -- <path-before-import>` lists the history of a
  file as apkg-fusion had it, for example
  `git log --full-history -- src/apkg/main.c` for `engine/src/apkg/main.c`.
  A plain `git log -- engine/<file>` stops at the import.

apkg-fusion stays readable as the record of how the engine was made. New work
on the engine happens here.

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
| `engine/include/apkg_release.h` | The release name of apkg and PkgManager 0.9 (one place) and the build identity. |
| `engine/src/*.c` | Services the engine links: archives, cryptography, ownership, HTTP. Also the inherited pkg command line, kept as a regression baseline (`build/pkg`, `build/apkg-provisional`), not shipped. |
| `engine/components/arospkg/src/pkgmanager/` | PkgManager 0.9: the arospkg 0.8 window, built with `-DAPKG_FUSION` on the engine. |
| `engine/components/arospkg/src/libpkg/`, `src/tls/` | The parts of the 0.8 library PkgManager 0.9 still uses (presentation, media, TLS for its own downloads). |
| `engine/tools/apkg-build`, `apkg-channel`, `apkg-publish` | Host tools that build, sign and publish packages and channels. |
| `engine/portal/` | The optional publishing portal (a server; not part of AROS releases). |
| `src/`, `tools/`, `tests/`, `docs/` (top level) | arospkg 0.8.x and the catalogue tools, unchanged. |

`engine/components/arospkg/` is a copy of arospkg taken into apkg-fusion and
changed there. Its `tools/` are older than the top-level `tools/`: the
catalogue is always built with the top-level tools. Merging the two copies
of the PkgManager sources is follow-up work after the merge.

## What stays from arospkg 0.8.x, and why

| Part | Stays because |
|---|---|
| The 0.8 client: `src/libpkg`, `src/pkg`, `src/pkgmanager`, `src/build*.sh`, `tools/make-rc.sh` | arospkg 0.8.8 is the stable release on ABIv11, mainline and the Pi. Its users keep it until a tested way from 0.8 to 0.9 exists; a fix for them is a 0.8.x release. |
| `apkg self-update` of 0.8 and the release archives it reads | 0.8 installations update themselves from the latest GitHub release of this repository (`arospkg-*.zip` in its `SHA256SUMS`). |
| The 0.8 catalogue: `tools/mkindex.py`, `catalogue*.py`, `publish_index.py`, `publish_github.py`, index v1, v2 and v3 | arospkg-index builds the 0.8 catalogue (its `main` branch) with these tools; its workflows pin them by commit (`TOOLS_REF`). |
| The 0.9 channel tools: `tools/mkchannel.py`, `publish_channel.py`, `package_check.py`, `review.py` | They sign the AROS Packages channel (arospkg-index, branch `channel`) from the same manifests. |
| `tools/apkg-pack` | Authors check and submit manifests with it; it serves both catalogues. Released on its own (`apkg-pack-v*`). |

## What the engine replaces

| 0.8 | 0.9 |
|---|---|
| `apkg` 0.8 (`src/pkg`) and its registry in `SYS:Packages/db` | `apkg` 0.9 (`engine/src/apkg/main.c`): roots with `.apkg` state, signed packages, transactions and recovery. A root with a 0.8 registry is refused by 0.9. |
| The 0.8 index (`index.json`) | Signed channels under trust policies. |
| Install and upgrade logic in `src/libpkg` | The engine's plans; PkgManager 0.9 calls the engine through its worker. |
| No system packages | `aros-base` and other system packages, system update and repair from a boot medium. |

## Building

One entry for every target, [`tools/build-apkg.sh`](../tools/build-apkg.sh):

```sh
sh tools/build-apkg.sh host       # engine/build/apkg, for the host tools
sh tools/build-apkg.sh test       # the engine's host test suites
AROS_V1_TC=... AROS_V1_SDK=... sh tools/build-apkg.sh aros-v1   # x86_64 ABIv1
AROS_V1_SDK=... AROS_CC=... AROS_AR=... sh tools/build-apkg.sh raspi
APKG_AROS_SDK=... APKG_AROS_TOOLS=... APKG_AROS_HOST_TOOLS=... sh tools/build-apkg.sh pomaros
```

- `aros-v1` writes `build/0.9/x86_64-aros-v1/apkg` and `PkgManager`. It needs
  the x86_64-aros-gcc toolchain (GCC 10.5) and the SDK of a mainline nightly
  or snapshot from 2026-11-24 on; binaries built with it need a nightly from
  that day or later.
- `pomaros` builds for PomAROS aarch64 with the AROS LLVM toolchain (clang
  20, `bin/` and `lib/generic/`), a PomAROS SDK and a `collect-aros` built
  for the build host. The `collect-aros` inside the published PomAROS SDK
  names the directories of the machine that made it and does not link
  elsewhere.
- The host build needs a C99 compiler, make and zlib; the tests also need
  Python 3.11 or later and lhasa.

## Version and build identity

`engine/include/apkg_release.h` names the release (`0.9.0-rc1`). apkg prints

```
apkg 0.9.0-rc1 (apkg-fusion common engine, build <id>, contract 2)
```

and PkgManager shows the same release and build in its About window and
`$VER`. The build id is the git commit of the sources for the host Makefile
and the x86_64 and Pi scripts, and a hash of the sources for the PomAROS
script. `apkg engine-info` is unchanged.

## Releases after the merge

- apkg 0.9 releases are published here, with a tag prefix of their own
  (proposed: `apkg-v0.9.0-rc1`); arospkg 0.8.x keeps its `v0.8.x` tags and
  apkg-pack its `apkg-pack-v*`. The 0.8 `apkg self-update` and PkgManager's
  Update arospkg read `SHA256SUMS` of the release GitHub marks as latest and
  take only files named `arospkg-<version>.<target>.zip`. A 0.9 release is
  therefore never marked latest while 0.8 installations exist, and its
  archives are named `apkg-<version>-r<N>-aros-<arch>-<abi>-<platform>`, so a
  0.8 installation is never offered 0.9 by mistake.
- A release raises `APKG_RELEASE` in one commit, builds every target from
  that commit with `tools/build-apkg.sh`, and records the commit in the
  release notes.
- AROS Snapshots and the Distribution Kit build apkg from a commit of this
  repository instead of apkg-fusion.
