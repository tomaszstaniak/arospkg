# Add apkg to an AROS you build yourself

For people who build AROS themselves. There are three steps. You can stop
after any of them, and the first needs neither AROS Snapshots nor the AROS
Distribution Kit:

1. [apkg and PkgManager on your system](#1-apkg-and-pkgmanager-on-your-system),
   with applications from AROS Packages.
2. [Your ISO with apkg already set up](#2-your-iso-with-apkg-already-set-up),
   so every installation has it.
3. [System updates from your own channel](#3-system-updates-from-your-own-channel).

## 1. apkg and PkgManager on your system

**You need** AROS x86_64 ABIv1 (mainline) from 2026-11-24 or later,
installed on a disk, and a network connection. Your own build of a
mainline commit from then on is suitable. For AROS x86_64 ABIv11 and AROS
Raspberry Pi AArch64 ABIv1, this step is the same with
[the archive for that system](../README.md#downloads); steps 2 and 3 are for
AROS x86_64 ABIv1 only.

**Download**
[apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run)
and its icon
[.run.info](https://github.com/tomaszstaniak/arospkg/releases/download/v1.1.0-r1/apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run.info)
into any drawer on AROS.

**Do**

1. Double-click the `.run` icon. It unpacks the drawer `apkg-1.1.0`
   next to itself and offers to run Install.
2. Answer yes, or double-click **Install** in `apkg-1.1.0`.

From a Shell instead (if it says the file is not executable, type
`Protect apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run +e` first):

```text
apkg-1.1.0-r1-aros-x86_64-abiv1-pc.run
CD apkg-1.1.0
Execute Install
```

**Check** that the last line Install shows is `RESULT ok: fresh`, then:

```text
apkg --version
apkg source-list SYS:Packages
```

The first line of the first command's output is `apkg 1.1.0`. The second lists AROS Packages at
`https://apkg.cc/packages/x86_64-aros-v1-native`. Start PkgManager from
`SYS:Tools/PackageManager` and install a program.

What Install changed: `C:apkg`, the drawer `SYS:Tools/PackageManager`,
and `SYS:Packages` for applications (apkg keeps its records beside it, in
`SYS:Packages.apkg-*`). Your system files are not registered with apkg;
you keep updating AROS your way, and the Install of a newer apkg archive
updates apkg and PkgManager. The [front page](../README.md#install) lists
the systems that Install treats differently.

### Your own repository next to AROS Packages

[Create a repository](https://github.com/tomaszstaniak/arospkg-index/blob/main/docs/create-a-repository.md)
describes the repository and how to add it to `SYS:Packages`.

A repository is added by its address. If its publisher is new to your
system, first give `SYS:Packages` a trust policy that names both AROS
Packages and the repository (`policy-combined.json` in that guide).
`apkg policy` prints the keys it will trust and the command to confirm
them, with `--confirm` and a long number. Then add the repository:

```text
apkg policy SYS:Packages RAM:policy-combined.json
apkg source-add SYS:Packages https://example.org/myrepo --yes
```

In PkgManager, **Settings > Preferences > Add...** takes the same address
and shows the repository's name, publisher and platform before
**Add Source**. Adding a source does not make its publisher trusted: a
repository whose key `SYS:Packages` does not trust is refused.

## 2. Your ISO with apkg already set up

You build the ISO with the AROS Distribution Kit from **your own ISO**
instead of one of our snapshots. In `distribution.toml` replace the line
`snapshot = ...` with

```toml
iso = "/path/to/your-aros.iso"
```

and follow the kit's [quick start](https://github.com/tomaszstaniak/aros-snapshots/blob/main/kit/README.md#quick-start).
The kit takes your system as it is, packs it as your `aros-base`, signed
with your keys, adds apkg and PkgManager, sets up `SYS:Packages` with
AROS Packages and the applications you list, and writes a new ISO with
the boot records of yours. An installation from that ISO has apkg ready
at its first start.

This is the same step that makes our managed snapshot every night: its
input is the plain ISO of a mainline build, given as `iso`. Your ISO must
be an AROS x86_64 ABIv1 PC ISO as the mainline build writes it (GRUB 2,
with `boot/grub/i386-pc/eltorito.img` and `efi.img`). The kit runs on
Linux.

Without the kit, the same can be done with apkg's own tools:
[a distribution by hand](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/distribution-by-hand.md).
Copy `apkg` from the archive of step 1 into `C:` of your tree first, if
your build has no `C:apkg`.

## 3. System updates from your own channel

A system installed from the ISO of step 2 is registered with apkg and
updates from your channel: you build the next release with the kit, add
it to your channel, and users start the new ISO and type
`Execute S:apkg-update-system DH0:`. See
[publish an update](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/publish-an-update.md).

A system set up only with step 1 is not registered: it has no system
updates through apkg. PkgManager's System Updates window says so: "This
installation uses apkg for applications only. System updates are managed
separately."

## What needs our snapshot or the kit

| Task | Our snapshot | Distribution Kit |
|---|---|---|
| apkg and PkgManager on your system (step 1) | no | no |
| Your own application repository | no | no; the kit can build one for you |
| Your ISO with apkg set up (step 2) | no: `iso = "your.iso"` | recommended; by hand also works |
| System updates from your channel (step 3) | no | recommended; by hand also works |

Our snapshots are the easiest base to start from: tested builds of one
mainline commit, each with its SDK and sources.
