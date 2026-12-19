<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 John Knipper -->

# Staging a signed system update

Use this handoff to update one signed system package on an **already managed**
installation. Fusion prepares the files, records the request, checks the root
journal and applies the update. The distribution boots an independent ISO or
RAM environment, mounts the right volumes, decides when to restart and
provides rescue. A fresh install still uses the
[installation path](system-packages.md#fetch-then-apply).

## Run the host test

Run this from the repository root on Linux or macOS with a C compiler,
Make, Python 3.11 or later and curl.

```sh
make test-system-staging
```

The [tests](../../tests/apkg/test_system_staging.py) create temporary
roots and sign a small synthetic `aros-base` for `x86_64-aros-v1-native`
with test keys. They install 1.0, edit a setting, add a user file and publish
2.0. The HTTP test stops the local server after staging. Other cases terminate
a separate process during placement and recovery. The second run exercises
the fallback for handlers without `ReplaceObject`. Expect `OK` twice.
Run `make test-fusion` for the integration suite.

## Try it with a boot ISO

Use a disposable VM and take a snapshot before starting. Build the client
from the same revision for the installed system and the ISO. Include
`src/apkg/staging.c` if you maintain your own source list. The repository's
`make -s print-apkg-sources` includes it. Use the supported ABI and CPU of
your image. The fixture above contains sample data and cannot boot a machine.

1. Install an older managed system with your installer. Check that the root
   policy trusts the channel and grants the signing authority system package
   permission. Put an exact copy of the canonical policy on the trusted boot
   image as `S:SystemPolicy`. Keep your channel ID and package name there too.
2. Use a persistent, private work drawer outside the target root. Create it
   once on a separate writable volume. Check volume identities on both boots.
   This example uses `DH0:` for the installed system and `DATA:Update` for
   work. Replace the sample channel ID and URL with yours. Save a user file
   and edit a configuration file declared by the package.
3. On the installed system, check the root first. If `list` fails, resolve
   that before staging. Publish a newer signed build and run the following
   commands in an AROS Shell.

```text
C:apkg list DH0:
C:MakeDir DATA:Update
Set channel cdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcd
Set endpoint https://updates.example.org/v1
C:apkg system-stage DH0: DATA:Update $channel aros-base $endpoint
```

Expect exit code zero and `system=staged`. The installed files and generation
should still be unchanged. `system=current` means there is no request to
boot. A failed stage must never trigger an automatic restart.

4. Disconnect the VM's network. Boot the independent ISO with its own
   `SYS:`, libraries, policy and client. Set the same channel ID again.
   Run the boot command even when `DATA:Update/Pending` is missing.

```text
Set channel cdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcd
C:apkg system-boot DH0: DATA:Update $channel aros-base --policy SYS:S/SystemPolicy --yes
```

**Do not label the installed volume `SYS`.** AROS finds a volume named
`SYS` before the `SYS:` assign. If the installed system's volume carries that
label, `SYS:` in the boot environment is the installed volume, not the ISO,
and every boot command refuses with status 2 because the root looks like the
running system. Give the installed volume another label, such as `System`,
and name the root by that label or by its device (`DH0:`).

**Check the return code immediately.** Only zero permits normal startup.
In a Shell script use `FailAt 1` to stop on any nonzero code and arrange for
the caller to stay in rescue. Some refusals are below the usual Shell
failure threshold. Do not retry in an unattended loop.

Add `--progress` to the boot command to get a line on stderr for every
5 percent of the files placed or recovered, such as `Placing files: 2373 of
4746`. Without it the command prints nothing while it works. The `system=`
and `status=` lines on stdout are the same either way.

5. Expect `system=applied`. Verify the installed files, the edited setting
   and the user file. Repeat the boot command. Expect `system=idle`, with no
   further change to the installed generation. Then boot the installed system.

```text
C:apkg verify DH0: aros-base --store DATA:Update/Store
C:apkg system-boot DH0: DATA:Update $channel aros-base --policy SYS:S/SystemPolicy --yes
```

## Interrupt and recover

Restore the VM snapshot and stage again. Keep the network disconnected and
the ISO first in the boot order. Reset during file placement, after the first
changed system file is visible. Boot the ISO again and repeat the same
`system-boot` command. Try a second reset during recovery. Check verification,
settings and the user file again. Record the commit, target, handler, return
code and `system=` line for each run.

| Observation | Expected behavior |
|---|---|
| Reset before the commit decision | The engine restores the old state. A matching request can then apply. |
| Reset during placement | The journal rolls forward. A completed recovery with no further installation reports `recovered`. |
| Reset after commit before acknowledgement | The matching build reports `current` and clears the request without reinstalling. |
| Missing request | A pending journal still requires recovery. A ready root with no request reports `idle`. |
| Missing work volume, wrong policy, damaged required archive or changed request | Stop in rescue on any nonzero result. Preserve the journal and work drawer for diagnosis. |
| Target resolves to the running AROS `SYS:` | Boot refuses before recovery or installation, with or without `ReplaceObject`. The engine refuses the same placement and its recovery outside the boot command too. Staging is allowed on the running system. |

For a negative test, damage a copy of the mirrored archive **before the first
apply** in a disposable VM. Expect a refusal, unchanged installed files and
a retained request. Restore the exact archive from the VM snapshot and retry.
Never clear a journal to force the machine to boot.

## When the boot command refuses

A refusal prints `system=refused` and the status on stdout, and one line on
stderr that names the cause and what to do. The status codes stay as they
were; several causes share status 8.

| Message on stderr | Status | What to do |
|---|---|---|
| this update drawer belongs to another installation | 8 | The drawer was made for a system that has since been replaced or copied. Use an empty drawer, or clear this one (below). |
| the staged request no longer matches the update drawer | 8 | `Pending` or `Mirror` changed after staging. Delete `Pending` in the drawer and stage the update again. |
| the channel copy in the update drawer is older than the channel this system already accepted | 8 | The drawer is behind the installed system. Delete `Pending` and stage again. |
| the update drawer holds an older version than the installed one | 14 | Nothing to apply. Delete `Pending`. |
| the Store in this update drawer is bound to a system at another path | 14 | The volume was renamed. See [renamed volumes](#renamed-volumes). |
| this root is the running system (SYS:) | 2 | Run the boot command from the boot environment. Check the volume label (above). |

Deleting `Pending` removes only the request. It never touches the installed
system or the journal: an interrupted operation is recovered from the journal
whether or not a request is there.

### A drawer left by a replaced installation

When a system is installed again over an old one, the new root gets a new
identity. A work drawer that still holds a request of the old root is refused
on every boot with status 8. Clear it with:

```text
C:apkg system-discard DH0: DATA:Update --yes
```

The command removes `Pending`, `Mirror`, `Store` and the owner record
`.apkg-stage-root`, and leaves other files in the drawer. It prints the
identity of the installation the drawer belonged to. It refuses, and changes
nothing, when:

- the drawer belongs to this system, under its current identity or one it
  had before a [renewal](operations.md#root-identity-renewal);
- the owner record is missing or damaged, so the owner cannot be told;
- the drawer's `Store` is bound to a system at another path, which may still
  use it. Check that the other system is gone, then delete the drawer by hand;
- the drawer's `Store` holds files but no owner record;
- the root is in the middle of an operation. Run the boot command first.

The command never runs on its own. Run it from the installed system or the
boot environment, once the cause is clear.

### Renamed volumes

The `Store` in the work drawer, like any store given with `--store`, records
the path of the root it belongs to in `.apkg-owner`. On AROS that path names
the volume, for example `System:`. After the volume is relabelled, the root
has another path and every command that would write to that store refuses
with status 14: staging, a boot that applies a request, and installs,
upgrades, repairs or `prune` that use the store. Nothing is changed or lost.
The installed files, the root state and the journal stay as they were, and
`verify` still reads the store. A pending request stays pending.

To recover, give the volume its old name back; the next boot applies the
request. To keep the new name, use an empty work drawer for staging; the old
drawer can be deleted once the system boots normally. For a `--store`
directory, use a new empty one. Repair of packages installed before then
needs their archives again from the channel. The owner record of the work
drawer itself (`.apkg-stage-root`) holds the root identity and survives a
rename.

## Integration details

The [client API](../../include/apkg_client.h) exposes
`apkg_client_system_stage` and `apkg_client_system_boot`. Both calls take
the root, work drawer, 32-hex-digit channel ID and package name. Stage takes
the endpoint. Boot takes trusted policy bytes and authorizes unattended
execution. The CLI requires `--yes` for boot. Neither call reboots the system.

- Keep `WORK` exclusive to this root and these calls. The client binds it to
  the root ID, keeps a signed file channel in `Mirror` and retained content
  in `Store`. A root that receives a new identity
  ([renewal](operations.md#root-identity-renewal)) takes its drawer along
  with `--stage-work WORK` at the same root path. For a fresh installation,
  exclude populated work drawers from the distribution image and create a
  private empty drawer on the target. Preserve live recovery data.
  Allow room for the archive, imported objects and temporary
  copies. Preserve both directories until the transaction is complete.
- Stage flushes the mirror, publishes `Pending` and flushes the work directory
  before reporting success. On AROS the handler must support `ACTION_FLUSH`.
  A failed flush can leave a visible request. Inspect it from rescue.
- `Pending` records the root, channel, snapshot, package, version, revision
  and descriptor digest. It contains no endpoint or policy. It is an
  unsigned request on trusted local storage. Boot checks the signed local
  selection and compares the entire record before starting a new plan.
  Never refresh `Mirror` independently while a request is outstanding.
- The [root journal](journal.md) governs an interrupted operation. Recovery
  runs first and can restore missing objects from the local archive. If the
  root state is temporarily aside, policy and identity are checked again
  after recovery. Acknowledgement follows success. An acknowledgement error
  can occur after commit, so inspect the root before retrying.
- A nonzero result with `system=pending` indicates unfinished recovery.
  `refused` and `unavailable` also require a rescue decision. Treat the
  return code as authoritative.
- The mirror carries one archive. Use a self-contained package or already
  satisfied dependencies. There is no automatic takeover, migration,
  rollback, boot image compatibility check or bootloader change.

See [test evidence and remaining target work](status.md#system-staging).
