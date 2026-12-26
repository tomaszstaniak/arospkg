# Publish an existing archive in AROS Packages

## Quick start

**You need** Python 3.11 or later, your program as a ZIP or LHA file at
an HTTPS address that keeps returning the same bytes, and, for the last
step, Git and the GitHub CLI (`gh`).

**Download**
[apkg-pack-0.3.0.pyz](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.3.0/apkg-pack-0.3.0.pyz).

**Do**

```sh
python3 apkg-pack-0.3.0.pyz init myapp.zip
python3 apkg-pack-0.3.0.pyz check --manifest myapp.arospkg.toml myapp.zip
python3 apkg-pack-0.3.0.pyz submit https://example.org/myapp.zip --manifest myapp.arospkg.toml --dry-run
python3 apkg-pack-0.3.0.pyz submit https://example.org/myapp.zip --manifest myapp.arospkg.toml --pr
```

`init` writes `myapp.arospkg.toml` beside the archive and asks for what it cannot read from the
archive. `check` works offline. `--dry-run` shows the catalogue entry and
the pull request, and sends nothing. `--pr` opens the pull request.

**Check** that `check` ends without problems and the pull request's
automatic check passes. After the merge your program appears in
PkgManager on the next **Refresh**.

The rest of this page explains each step, system packages and what to do
when a check fails.

## About this guide

For application authors. This guide uses **apkg-pack 0.3.0**. A package you submit reaches **apkg 1.0** and, for applications, **arospkg 0.8.x**; see [Coming from arospkg 0.8](../../README.md#coming-from-arospkg-08).

AROS Packages is the shared package repository of apkg, kept in [arospkg-index](https://github.com/tomaszstaniak/arospkg-index). arospkg 0.8.x reads the catalogue files on its `main` branch; apkg 1.0 reads the signed channel on its `channel` branch, at `https://apkg.cc/packages/<target>`. This guide is for an author who already publishes a ZIP, for example on AROS Archives, Aminet or a GitHub release, and wants apkg to install it. You keep the archive as it is. You write one small manifest beside it, check the two together and submit them.

You do not build anything for apkg 1.0 and you do not run a channel of your own. After a maintainer accepts the submission, the catalogue signs the package and publishes it for apkg 1.0. Application packages also reach arospkg 0.8.x, through its catalogue files.

You host the ZIP and nothing else. Nobody copies it to another server. apkg 1.0 downloads your ZIP from your address, checks its size and SHA-256, and builds the signed package from it on the user's computer. The catalogue publishes only the signature and a few small files that say which file of your ZIP goes where. If the bytes at your address change or disappear, apkg refuses to install that version and says why.

You need Python 3.11 or later and [apkg-pack 0.3.0](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.3.0/apkg-pack-0.3.0.pyz) or newer ([checksums](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.3.0/SHA256SUMS), [release notes](https://github.com/tomaszstaniak/arospkg/releases/tag/apkg-pack-v0.3.0)). The release includes a README and two sample manifests. Submitting with `--pr` also needs Git and the GitHub CLI.

## 1. Prepare

Upload the archive to an HTTPS address that will always return the same bytes, and keep it there for as long as people may install that version. A new release gets a new file name or a new address. The same ZIP can serve AROS Archives, Aminet and apkg. A ZIP may be up to 1 GiB. An LHA archive works too, up to 64 MiB for apkg 1.0 (arospkg 0.8.8 reads LHA archives up to 256 MiB).

Keep the manifest alongside your project files, outside the archive. Start with [example-app.toml](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.3.0/example-app.toml) for an application in its own drawer:

<!-- validate: none -->
```toml
# Archive layout: MyApp/MyApp and MyApp.info at the top level.
id              = "myapp"
version         = "1.2"
revision        = 1
summary         = "Display a short welcome message"
category        = "utility/misc"
# license       = "MIT"  # Set this to your project license if known.
kind            = "app"
arch            = "x86_64"
abi             = "v1"
subdir          = "MyApp"
icon            = "MyApp.info"
depends         = []
depends_checked = true
```

apkg-pack can also write the manifest for you from the archive: `apkg-pack init mytool-1.0.x86_64-aros-v1.zip` reads the programs' CPU and the layout, proposes the files under `Prefs/Env-Archive/` of a system package as `config`, and asks for the rest (`--help` lists the options for a run without questions). Check what it wrote before you go on. If your archive already holds an `application.json` (made by `apkg-pack build`), `init` does not copy its `[launch]`: add the same `[launch]` to the manifest, or the check reports the difference.

`license` is optional. Give it when you know it: people see it before they install. A library the program needs from the system goes into `requires_system`; see [requirements](metadata.md#requirements-and-dependencies).

Use [example-system.toml](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.3.0/example-system.toml) for files installed relative to `SYS:`. The following commands use this example. Substitute your own package ID, paths and archive URL.

<!-- validate: none -->
```toml
# Paths are relative to SYS:. Include both files in the archive.
# System/MyTool/MyTool
# Prefs/Env-Archive/MyTool.prefs
id              = "mytool"
version         = "1.0"
revision        = 1
summary         = "Display a system status report"
category        = "utility/misc"
arch            = "x86_64"
abi             = "v1"
kind            = "system"
depends         = []
depends_checked = true
config          = ["Prefs/Env-Archive/MyTool.prefs"]
```

Do not write `url`, `size`, `sha256` or `status`. The tools measure the archive and fill them in. The [metadata reference](metadata.md) explains every field.

**`arch` and `abi`** name the system the programs were built for:

| arch | abi | system |
|---|---|---|
| `x86_64` | `v1` | mainline AROS x86_64 |
| `x86_64` | `v11` | ABIv11 distributions |
| `aarch64` | `v1` | AROS for the Raspberry Pi |

The check reads the CPU from the programs. It cannot see the ABI, so take it from your build configuration. A build for two systems is two archives and two manifests.

## 2. Check

```text
python3 apkg-pack-0.3.0.pyz check --manifest example-system.toml mytool-1.0.x86_64-aros-v1.zip
```

The check works offline. It prints the archive's size and SHA-256, every problem with a number, where it is and how to fix it, and a preview of where each file will be installed. For an application the paths start with `SYS:Packages/<id>/`. For a system package they are paths on the system volume, such as `SYS:C/` or `SYS:Prefs/Env-Archive/` (`ENVARC:`). `--list` shows every path instead of the first ones.

Fix what it reports and run it again until it ends with `ok`. A clean check is not a test: install and start the program on AROS before you submit.

## 3. Submit

Look at the submission first. Nothing is written or sent:

```text
python3 apkg-pack-0.3.0.pyz submit https://example.org/mytool-1.0.x86_64-aros-v1.zip --manifest example-system.toml --dry-run
```

`submit` downloads the archive from the address, checks it against the manifest again, and shows the catalogue entry it would add and the pull request it would open: the branch, the title and the text. A dry run needs Git, nothing else.

When it looks right, open the pull request:

```text
python3 apkg-pack-0.3.0.pyz submit https://example.org/mytool-1.0.x86_64-aros-v1.zip --manifest example-system.toml --pr
```

It uses your GitHub login and a fork when you cannot push to the catalogue. Without the GitHub CLI, attach the dry run's output to an issue instead.

The pull request is checked automatically with the same rules as your local check. A maintainer reviews it. The merge is the approval. Then the catalogue is published: application packages for apkg 1.0 and arospkg 0.8, system packages for apkg 1.0 only.

## System packages

Use `kind = "system"` only for files that must go into the system itself: libraries, commands, preferences. Everything else is an application in its own drawer, which is easier to install and to remove.

- **Layout.** The top of the archive stands for the system volume. `C/Foo` in the archive is installed as `SYS:C/Foo`. If the system tree is a drawer inside the archive, name it with `subdir`; other files at the top, such as a ReadMe, are then not installed. `icon` and `[launch]` do not apply.
- **Your own paths.** Each file belongs to one package. A file that another system package lists, `aros-base` included, is a conflict: apkg refuses the whole installation and names the file, also with `--takeover`. Do not ship files the system already has, such as `S/Package-Startup` at the top or a library from `Libs/`. Put your files in a drawer of your own, for example `System/MyTool/`, and add one entry `Prefs/Env-Archive/SYS/Packages/<name>` that holds that drawer's path. At every start `S:Startup-Sequence` changes to that drawer and runs its `S/Package-Startup`. Drawers are shared: two packages may put files into the same drawer.
- **Configuration.** List in `config` the files a person may edit, relative to the system volume. An update keeps an edited copy and replaces the others. Files a person adds beside yours are never touched.
- **Paths.** Every path is printable ASCII, at most 32 drawers deep. `db` and `.pkg` at the top, and names starting with `.apkg` or `.pkgold`, belong to apkg. The check refuses them.
- **Other CPUs.** A system tree may hold files for another CPU, for example i386 libraries for an ABIv0 layer. The check reports them and does not refuse them.
- **Review.** A system package can replace any file it lists. The catalogue therefore signs it with a separate system key, and only after a maintainer has read every path and recorded that exact archive, by its SHA-256, in `system-packages.toml` of the catalogue. A new archive, even a new revision, is reviewed again. Until then apkg keeps offering the previous reviewed version.
- **Removing.** apkg 1.0 cannot remove a system package. A newer version replaces its files, and files it no longer lists are deleted if nobody changed them.

### How people install a system package

Only apkg 1.0 installs a system package, and it never changes the `SYS:` it is running from. PkgManager shows system packages but does not install them into the running system. The arospkg 0.8.8 `apkg` does not have these commands.

A person installs your package with apkg 1.0 started from the AROS boot medium, with the installed disk attached, here as `DH0:`. If the boot medium has no apkg 1.0, the `apkg` of the installed system or of the [standalone archive](../../README.md#downloads) can be run from any other drawer, for example `RAM:`. For mainline AROS x86_64 the command is:

```text
apkg channel-update DH0: https://apkg.cc/packages/x86_64-aros-v1-native/ 091dcba5ce29888f9f28970319dac1df mytool --policy policy.json --target x86_64-aros-v1-native --yes
```

`policy.json` is the trust policy of AROS Packages, published at `https://apkg.cc/packages/policy.json`. The channel ids of the other systems are in `channels.json` beside it.

- **A disk apkg did not manage before** is set up with that policy, and your files are installed. Every other file on the disk stays as it is and belongs to no package.
- **A disk apkg already manages**, for example one with `aros-base` from a distribution, keeps its own policy. `--policy` must then name that policy file, and it must already trust the AROS Packages system authority, or apkg refuses.
- **Files unpacked by hand earlier.** If the person had unpacked your ZIP onto the disk before, apkg stops at the first file that differs and names it. With `--takeover` it replaces those files with the reviewed ones and keeps edited configuration files.
- **Updates.** The same command installs a newer reviewed version. It keeps edited configuration files and the person's own files, and leaves `aros-base` alone. An `aros-base` update leaves your files alone too.
- **Without a network on the boot medium.** apkg downloads your ZIP from its address. Prepare a mirror on the running system first, onto a disk that survives the restart, then point the command at it:

```text
apkg init RAM:Mirror-Root x86_64-aros-v1-native policy.json --yes
apkg channel-mirror RAM:Mirror-Root https://apkg.cc/packages/x86_64-aros-v1-native/ 091dcba5ce29888f9f28970319dac1df mytool Work:MyTool-Mirror
```

After the restart from the boot medium, use `Work:MyTool-Mirror` in place of the address in `channel-update`.

## The next release

Upload the new archive under a new address. Change `version`, or raise `revision` for a rebuild of the same version, and submit again. Different bytes under a published version and revision are refused. A system package also waits for its review.

An application's drawer must not hold programs for another CPU (an m68k or PowerPC build beside the AROS one, original Amiga game files that are programs), and every installed name must be printable ASCII without `\`. `apkg-pack check` names such members. Remove or rename them in your next archive. Until then a maintainer can leave exactly those members out of the signed package in the catalogue's `aros-packages.toml` (`[[leave_out]]`, for that archive's SHA-256), when the program works without them; every other file is installed with your bytes. A name that is not UTF-8 is read there as Latin-1, the AROS character set.

If the new archive cannot be downloaded, its bytes differ from the manifest, or it cannot be built, the channel keeps the version it already has and the maintainers see the reason in the publication run. A version leaves the channel only when a newer one replaces it or a maintainer withdraws it in the catalogue's `aros-packages.toml`.

## Testing and Experimental releases

A release people should not get by accident says so in its manifest, with one line. The browser OWB, as long as its author does not consider the port ready for everyday use, would be described like this:

<!-- validate: none -->
```toml
id = "owb"
version = "12.0"
revision = 42
maturity = "experimental"
summary = "Web browser based on WebKit"
category = "network/browser"
kind = "app"
arch = "x86_64"
abi = "v1"
subdir = "OWB"
depends_checked = true
```

Use `"testing"` for a release candidate: it is meant to become the next stable release and you want reports. Use `"experimental"` for a program that may not work at all. A stable release has no `maturity` line.

Check and submit it as any other release. You need the apkg-pack that comes with apkg 1.1; version 0.3.0 does not know the field, and the check on the pull request refuses what it writes.

### Who gets it

| Client | Testing or Experimental release |
|---|---|
| apkg 1.1 | Listed with its level. Installed with `apkg install --experimental owb` (or `--testing`), or after the user confirms it in PkgManager. |
| apkg 1.0 | Not listed. It keeps seeing your stable release, if there is one. |
| arospkg 0.8.8 | Gets your stable release. If there is none, it refuses to install the package and asks for a newer apkg. |

Someone who installed an Experimental release is updated to whatever is newest: Experimental, Testing or Stable. From Testing, updates go to Testing or Stable. Once a user has a Stable release, only Stable ones follow, until they ask for another level again.

### Stable and Experimental side by side

Each level has a manifest of its own in the catalogue, and `apkg-pack submit` picks the file:

| Release | File in `manifests/` |
|---|---|
| Stable | `owb.x86_64.v1.toml` |
| Testing | `owb.x86_64.v1.testing.toml` |
| Experimental | `owb.x86_64.v1.experimental.toml` |

Submitting an Experimental release therefore leaves your stable one alone. Every release needs its own version or revision: 12.0 revision 42 cannot be Experimental and Stable at once.

### From Experimental to Stable

1. Take out the `maturity` line and raise `version` or `revision`. The archive itself may stay the same.
2. Submit it. In the same pull request, delete the old `.experimental.toml` file. If you forget, the catalogue stops offering that release anyway, because the stable one is newer, and the publication run says that the file can go.
3. After the merge everybody is offered the stable release, and those who had the Experimental one are updated to it.

For the next round, submit an Experimental release with a higher version. Users on Stable stay where they are.

To take back an Experimental release without a stable one to replace it, ask the maintainers to withdraw it. Copies already installed stay on the users' disks.
