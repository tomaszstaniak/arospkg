# Publish an existing archive in AROS Packages

AROS Packages is the shared package repository of apkg. This guide is for an author who already publishes a ZIP, for example on AROS Archives, Aminet or a GitHub release, and wants apkg to install it. You keep the archive as it is. You write one small manifest beside it, check the two together and submit them.

You do not build anything for apkg 0.9 and you do not run a channel of your own. After a maintainer accepts the submission, the catalogue signs the package and publishes it for apkg 0.9. Application packages also reach apkg 0.8.

You host the ZIP and nothing else. Nobody copies it to another server. apkg 0.9 downloads your ZIP from your address, checks its size and SHA-256, and builds the signed package from it on the user's computer. The catalogue publishes only the signature and a few small files that say which file of your ZIP goes where. If the bytes at your address change or disappear, apkg refuses to install that version and says why.

You need Python 3.11 or later and an apkg-pack newer than 0.2.0 (`python3 apkg-pack.pyz check --help` lists `--manifest`). See [Install](authoring.md#install). Submitting with `--pr` also needs Git and the GitHub CLI.

## 1. Prepare

Upload the archive to an HTTPS address that will always return the same bytes, and keep it there for as long as people may install that version. A new release gets a new file name or a new address. The same ZIP can serve AROS Archives, Aminet and apkg. An LHA archive works too, up to 64 MiB; a ZIP may be up to 1 GiB.

Then write the manifest, for example `eleven.toml`. Keep it with your project, not in the archive. An application:

<!-- validate: none -->
```toml
id              = "myapp"
version         = "1.2"
revision        = 1
summary         = "One line about what it does"
category        = "utility/misc"
license         = "MIT"
kind            = "app"
arch            = "x86_64"
abi             = "v1"
subdir          = "MyApp"
icon            = "MyApp.info"
depends         = []
depends_checked = true

[[requires_system]]
type = "library"
id   = "muimaster.library"
```

A system package, whose files go into the system itself:

<!-- validate: none -->
```toml
id              = "eleven"
version         = "0.7"
revision        = 1
summary         = "Run ABIv0/ABIv11 software on mainline AROS"
category        = "emulation"
arch            = "x86_64"
abi             = "v1"
kind            = "system"
depends_checked = true
config          = ["Prefs/Env-Archive/SYS/Packages/EmuV0", "Prefs/Env-Archive/SYS/Packages/EmuV11"]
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
python3 apkg-pack.pyz check --manifest eleven.toml eleven.x86_64-aros-202612.zip
```

The check works offline. It prints the archive's size and SHA-256, every problem with a number, where it is and how to fix it, and a preview of where each file will be installed. For an application the paths start with `SYS:Packages/<id>/`. For a system package they are paths on the system volume, such as `SYS:C/` or `SYS:Prefs/Env-Archive/` (`ENVARC:`). `--list` shows every path instead of the first ones.

Fix what it reports and run it again until it ends with `ok`. A clean check is not a test: install and start the program on AROS before you submit.

## 3. Submit

Look at the submission first. Nothing is written or sent:

```text
python3 apkg-pack.pyz submit https://example.org/eleven.x86_64-aros-202612.zip --manifest eleven.toml --dry-run
```

`submit` downloads the archive from the address, checks it against the manifest again, and shows the catalogue entry it would add and the pull request it would open: the branch, the title and the text. A dry run needs Git, nothing else.

When it looks right, open the pull request:

```text
python3 apkg-pack.pyz submit https://example.org/eleven.x86_64-aros-202612.zip --manifest eleven.toml --pr
```

It uses your GitHub login and a fork when you cannot push to the catalogue. Without the GitHub CLI, attach the dry run's output to an issue instead.

The pull request is checked automatically with the same rules as your local check. A maintainer reviews it. The merge is the approval. Then the catalogue is published: application packages for apkg 0.8 and 0.9, system packages for apkg 0.9 only.

## System packages

Use `kind = "system"` only for files that must go into the system itself: libraries, commands, preferences. Everything else is an application in its own drawer, which is easier to install and to remove.

- **Layout.** The top of the archive stands for the system volume. `C/Foo` in the archive is installed as `SYS:C/Foo`. If the system tree is a drawer inside the archive, name it with `subdir`; other files at the top, such as a ReadMe, are then not installed. `icon` and `[launch]` do not apply.
- **Configuration.** List in `config` the files a person may edit, relative to the system volume. An update keeps an edited copy and replaces the others.
- **Paths.** Every path is printable ASCII, at most 32 drawers deep. `db` and `.pkg` at the top, and names starting with `.apkg` or `.pkgold`, belong to apkg. The check refuses them.
- **Other CPUs.** A system tree may hold files for another CPU, for example i386 libraries for an ABIv0 layer. The check reports them and does not refuse them.
- **Review.** A system package can replace any file it lists. The catalogue therefore signs it with a separate system key, and only after a maintainer has read every path and recorded that exact archive, by its SHA-256, in `system-packages.toml` of the catalogue. A new archive, even a new revision, is reviewed again. Until then apkg keeps offering the previous reviewed version.
- **Installing.** Only apkg 0.9 installs a system package, and only into a system whose trust policy includes the AROS Packages system key. A system can choose to trust applications only.
- **Removing.** apkg 0.9 cannot remove a system package. A newer version replaces its files, and files it no longer lists are deleted if nobody changed them.
- **The running system.** apkg 0.9 does not change the `SYS:` it is running from. A system package is installed or updated from another boot, for example the boot ISO with the installed disk attached. Whether a first installation that only adds files may run on the live system is still being decided.

## The next release

Upload the new archive under a new address. Change `version`, or raise `revision` for a rebuild of the same version, and submit again. Different bytes under a published version and revision are refused. A system package also waits for its review.
