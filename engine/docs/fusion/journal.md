<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 John Knipper -->

# Common journal: initial initialization/install executor

This is the protocol for the first operation subset, following the immutable
context/plan model. Runtime qualification remains distinct from this protocol.
Multi-volume operations are not enabled. Self-update of a client installed in
one root is an ordinary package transaction on this journal; see
[the single-root profile](#single-root-self-update). Legacy self-update records
remain migration evidence, never a second engine.

The active journal is `transaction` in the root's data drawer
(`<home>/roots/<root_id>/transaction`, [layout.md](layout.md);
`<physical-root>.apkg-transaction` in the earlier layout), on the root's
volume. Preparation first uses a mode-0700 sibling
`prepare.<operation-id>` beside it (`<physical-root>.apkg-prepare.<operation-id>`
in the earlier layout). Only after intent, local staging,
identities and `ready` have been flushed is that directory renamed exclusively
to the active path and its parent flushed. No managed publication starts before
this step. The draft name has the same suffix length as retained history, so it
does not reduce the existing filename budget.
This permits durable intent before creating an absent root. A nonblocking lock
on the existing parent serializes cooperating mutations (coarser than per-root,
intentionally). Parent alias resolution and device/inode identity are checked.
Readers never lock or recover. The active journal's presence reports PENDING,
including after the database commit while cleanup is unfinished. Private drafts
are not active transactions: readers see the unchanged root during preparation,
and cooperating writers still serialize on the parent lock.

Journal contents are bounded canonical `plan`, `plan-sha`, `old-state` (install),
`new-state`, private `tree` staging, `tree-id`, random `archive-id` and durable `ready` / `decision`
markers. A decision marker is authoritative intent to roll forward; progress
callbacks and intermediate audit observations are not commit decisions. Recovery
checks real state/content/identity; it never trusts a guessed last-completed step.
Only relative validated package paths and the exact bound root can be mutated.

| Boundary | Normal effect | Interrupted execution/recovery |
|---|---|---|
| Before journal | Validate approval, root snapshot, policy, destination absence, volume and lock | STALE/UNCHANGED; no managed writes |
| Private preparation | Write/flush plan and before/after bytes; build/flush staging and record identities in the private draft | No active journal or managed changes; a killed process can leave a private orphan, without blocking explicit retry |
| Publish ready journal | Flush `ready`, exclusively rename the physically bound draft to the active path, flush parent | The active directory is complete and recoverable; an existing foreign coordinator is never overwritten |
| Ready | Recheck before any managed payload publication | Without decision: preserve original state, remove only verified owned staging/publication |
| Install apply | Rename staged tree to absent package directory without overwrite | Without decision, restore by removing only the exact recorded tree if all bytes/entries still match; foreign changes require manual recovery |
| Decision | Create/flush decision marker, flush journal | Every subsequent recovery rolls forward; cancellation is deferred |
| State publication | Replace state ([atomically or through its aside](#replacement-without-replaceobject)); initialize publishes staged metadata/root without overwriting | Accept already-published exact new state, or old state held aside, otherwise finish from retained bytes; remove a leftover aside; different state is unresolved |
| Completion | Flush affected directories, retain accurate result, atomically archive journal, flush parent | Cleanup interrupted: repeat verification/archive; never apply twice |

A normal preparation failure removes only its own physically bound draft and
flushes the parent. Cleanup failure reports unchanged managed state with the
private diagnostic path; it does not fabricate a pending transaction. Replaced
drafts and unrelated orphans are preserved. Process-death orphans are retained
privately; garbage collection is not implemented. A preexisting active directory
with incomplete/corrupt intent still blocks recovery and is never automatically
deleted on the assumption that it belongs to an unpublished draft.

Before commit, cancellation or write failure attempts restoration. Its result
separates UNCHANGED, RESTORED and NEEDS_RECOVERY from its error/cancel code. After
decision an error remains NEEDS_RECOVERY; no rollback across the decision.
Result storage is allocated before mutation. Missing remote archives cannot
prevent recovery: approved descriptor, payload and both state records are local.
Unrecognized journal features/schema, changed state, edited published files,
foreign entries or missing retained content block recovery and preserve evidence.

Initialization uses a staged complete root when absent, or staged `.apkg` when
the root directory already exists. The recorded tree identity distinguishes a
published tree from an unrelated replacement. Recovery follows the plan's
recorded anchor, not the current filesystem: a root that was absent at
planning and exists without the exact new state was made by someone else, and
recovery leaves it and the journal untouched. A linked `.apkg` or state file
blocks recovery as it blocks reading. An existence check that fails is an
error, never an absence. Initial trust grants are part of
the approved new state. Legacy metadata and a pre-existing journal are refusals.

Fault checkpoints: 1 private preparation, 1201–1204 draft creation/records/staging/
ready-before-publication, 1205 active publication before parent flush, 2 ready, 3 payload published, 4 decision,
5 state published, 6 recovery start, 7 recovery completion before cleanup.
[System package placement](system-packages.md#recovery) adds 201–209 after the
decision and, for [objects in use](system-packages.md#objects-in-use), 1304–1307,
210 to 213. The [in-use check](#a-live-tree-in-use) adds 1301, 1302 and 1303, and
the [exchange of a held drawer's contents](#a-held-package-drawer) adds 110 to
115.
The test build supports injected I/O failure or process termination at these
points. Production builds have no environment-driven fault injection. Tests
must cover recovery interrupted again, changed live files, offline recovery,
competing processes, stale approvals and late cancellation. Process tests prove
process-death behavior only. Power-loss/DOS-handler claims require independent
runtime evidence; fsync/flush and atomic-replace capabilities must succeed or
mutation reports failure. Cross-volume participants remain unsupported until
SELF-UPDATE supplies a reviewed activation/recovery protocol.

## Replacement without ReplaceObject

`ReplaceObject` replaces a regular file atomically. It exists from dos.library
50.84, and a handler must implement `ACTION_REPLACE_OBJECT`; SFS and FFS answer
`ERROR_ACTION_NOT_KNOWN` (a handler lacking the optional group that carries it answers `ERROR_NOT_IMPLEMENTED`, treated the same). On every other system a replacement takes three steps:

1. the current file moves to its aside name, `.pkgold` and the FNV-1a hash of
   its name in the same directory (short enough for FFS's 30 characters);
2. the new file takes the name;
3. the aside goes.

Nothing is deleted before the new file is in place, and only regular files are
replaced or set aside. While the file itself is missing, its last complete
contents are under the aside name: `pkg_fs_read` returns them, so a source
profile reader sees the old or the new profile. With the file present, an aside
is the leftover of an interruption after step 2, and the next replacement
removes it.

State is published only after the commit decision, with the whole new state in
the journal. Recovery accepts a state that is missing while its aside holds the
expected bytes, republishes, and removes a leftover aside before archiving the
journal. A root with an unfinished replacement therefore reads as pending, never
as damaged. The host model forces this path (`pkg_fs_test_replace`, or
`APKG_TEST_REPLACE_ASIDE` for a whole suite) and stops the process after each
step.

Design review: intent precedes publication; init can be journalled before root
creation; no-overwrite directory publication protects foreign directories;
commit is separate from state replacement; all rollback bytes are local; recovery
is itself restartable. Directory/handler durability and uncooperative filesystem
writers remain explicit platform boundaries, not claims inferred from host tests.

Completed journals are renamed without overwrite to
`history/<random-id>` in the root's data drawer (`<root>.apkg-history.<random-id>`
in the earlier layout). They retain the plan, before/after records and
any restored payload. They are not active transactions. No incremental deletion
of an authoritative journal is allowed: a death during recursive deletion could
otherwise leave an unparseable active transaction. Rollback moves an owned tree
into the retained journal instead of deleting its bytes.

A journal is kept as long as something can go back to it. Each committed change
of packages, and `apkg prune`, remove what cannot be used any more. The latest
package change stays complete, for `rollback-last`. The change that put the
present version of an application in place of another one stays with its records
only, for `rollback-package`; its files are objects of the store. `apkg prune
--all` removes these return points too. Removal first renames the journal to a
draft name (`prepare.<id>`), which rollback does not read, and then deletes it;
the next prune finishes a removal that was cut short. A journal whose old tree
something still holds stays until it is free: a file or drawer of the old
version can be opened after the change moved it into the journal. A journal
that cannot be removed does not keep the others, and no failure here fails the
transaction. Asked for a journal that was removed, rollback answers
`APKG_STALE`, as it does for one that is present and out of date.

### What is read again after the decision

Before the decision every tree of the change is read twice: when it is
prepared, and right before the marker is written. An operation on
applications that goes on in the same process, under the same lock, then only
recognises its drawers: the live and the held one by volume and object number,
the state by its bytes, the journal by its markers, digests and states. A
drawer exchanged in between is seen; files changed inside it in that moment
are the user's edits, which `verify` shows. A volume without object numbers,
as FAT, cannot tell drawers apart, so their files are read again there.

Recovery of an operation that was cut off, and every change of a system
package, reads all files again. Neither size nor time of a file is taken as
proof of its contents.

## A live tree in use

A change moves the live tree of a package into the journal. On AROS a lock
follows its object through a rename, so anything that names the old tree goes
on naming it inside the history archive, and a program that keeps a data file
open would go on writing there. Two cases are treated differently:

- **A file or a drawer inside the package drawer is held.** The change is
  refused.
- **Only the package drawer itself is held**, by a Shell's current directory,
  an assign or the `PROGDIR:` of a running program. Upgrade, rollback, repair
  and a replacement [exchange its contents](#a-held-package-drawer) and keep
  the drawer. Remove renames the drawer into the journal; the holder then names
  an object that no longer has a name in the root.

The test is an exclusive lock, released at once. DOS grants it only when
nobody else holds a lock on the object. It is tried on every file and drawer
of the package, and on the package drawer; links are not followed. Nothing is
changed by it. The refusal is `APKG_BUSY`, with the held file or drawer as the
subject and the text "in use; close the program that uses it and try again. If
none is running, restart the system". A restart is needed when a library or
driver still holds the object: on mainline x86_64 a program that opened OpenGL
leaves files of its drawer in use after it exits. A running program that holds
no file is not recognised. Jumpstart, started from its icon, was removed while
it ran on x86_64 ABIv1 and ABIv11; in other runs on ABIv1 the same step was
refused because Jumpstart.info was held at that moment. arospkg 0.8.8
removed it in the same way.

The refusal concerns one operation. `upgrade --all` runs each package as an
operation of its own and continues with the next one.

A system package has no tree to rename; its files are asked for one by one,
see [objects in use](system-packages.md#objects-in-use).

Every participant whose existing tree leaves its name is checked: upgrade,
remove, repair, rollback and a replacement chosen by resolution. A participant
that was absent before is not, since nothing live is moved.

| Check | When | A refusal |
|---|---|---|
| First | After the stale-plan checks, before the private draft exists | UNCHANGED: no draft, no journal, no archive, nothing to recover |
| Second | After `ready`, for each participant right before its tree is changed. It also decides between the rename and the exchange | Goes through the journal: trees already moved are put back, the result is RESTORED and the attempt is archived like any restored one |

A mutation that finds another operation holding the root (the lock of
execution, recovery and pruning) refuses with `APKG_BUSY` and the root as the
subject; so do the work drawer of `system-stage` and `system-boot` and a
mirror directory held by another call.

The drawer the running client was started from is held by that process for as
long as it runs. It is an ordinary case of a held package drawer.

### A held package drawer

If the package drawer is not held, the whole tree is renamed: the live one to
`old-N`, the staged one from `new-N` to the live name. N is the number of the
participant. If the drawer is held and the participant has a tree before and
after the change, its entries are exchanged instead, each with one rename:

| Step | On disk | Fault point |
|---|---|---|
| 1 | Marker `swap-N` is written and flushed | 110, after the marker |
| 2 | Drawer `old-N` is created. Every top-level entry of the live drawer is moved into it, and it gets the attributes of the old drawer | 111, after each move |
| 3 | Marker `swap-out-N` is written and flushed | 112, after the marker |
| 4 | Every entry of `new-N` is moved into the live drawer, which gets the attributes of the new version | 113, after each move |

At any point each entry is in exactly one place, and the markers say which way
the remaining ones go. Before the decision, recovery goes back:

1. If `swap-out-N` exists and `swap-undone-N` does not, the entries of the live
   drawer are moved back to `new-N` (114), and marker `swap-undone-N` is written.
2. The entries of `old-N` are moved back into the live drawer (115), which gets
   its old attributes. The empty `old-N` is removed.

Both steps can be interrupted and repeated. After the decision, recovery rolls
forward as for a renamed tree. While an exchange is undone, the live drawer is
recognised by volume and object number. A file that a running program wrote
into it meanwhile is not an error; undo step 1 moves it to `new-N` with the
other entries.

A program that holds the drawer keeps the code it has loaded and finds the new
files under `PROGDIR:`. It uses the new version after a restart.

### Limits, tests and measurements

Limits. The check is a moment, not a hold: a lock taken between the second
check and the rename is not seen. A handler that answers an exclusive lock
with anything but success or `ERROR_OBJECT_IN_USE` fails the operation with
`APKG_IO` before anything is written. A host has no such lock and no check;
there the refusal and its recovery are exercised through fault points 1301
(first check), 1302 (second check, first participant) and 1303 (second check,
a later participant), which stand for the answer "held" or stop the process.
The variable `APKG_TEST_HELD_DRAWER` names one package drawer that a test build
treats as held. The tests `HeldDrawer` in `tests/apkg/test_in_use.py` use it:
they stop the process at 110 to 113 and at the later points of the journal,
and stop the recovery itself at 114 and 115.

Measured on mainline x86_64 (`dos.library` 50.89, 2026-11-18), with a second
process holding the file open through `Open()`:

| Volume | File open `MODE_OLDFILE`, `MODE_READWRITE` or `MODE_NEWFILE` | Its drawer meanwhile | 400 exclusive locks |
|---|---|---|---|
| `RAM:` | refused, `ERROR_OBJECT_IN_USE` (202) | granted | 0.02 s |
| SFS | refused, 202 | granted | 0.04 s |
| FAT32 | refused, 202 | granted | 0.96 s |

An open file does not hold its drawer, which is why files are tried as well.
The same answers came from ABIv11 x86_64 (AROS One, `dos.library` 50.77:
`RAM:`, SFS, FAT32) and from the Raspberry Pi AArch64 (`dos.library` 50.89:
`RAM:`, FAT32), with the same times on `RAM:` and SFS. FFS has not been
measured.

On all three systems (`RAM:` everywhere, SFS on both x86_64 systems)
`upgrade` refused with an assign on a sub-drawer and with a file held open,
leaving no draft or archive, and succeeded once the holder was gone. On
mainline and the Pi the error named the held object; the ABIv11 Shell has no
error redirection, so only the refusals were recorded there. These
measurements are from before the exchange of a held drawer's contents, which
is covered by the host tests. Repair and rollback take the same path as
upgrade.

## Single-root self-update

`apkg_client_self_update` and `apkg self-update` update a client that is a file
of a package installed in the root. The running client's path must name a file
of that package's descriptor, and its bytes must equal the recorded hash; an
edited client is repaired first. The candidate is the newest trusted channel
entry of the same authority, name and target that carries the client at the
same path. Incomparable newer releases refuse. The update is then the shared
channel plan, confirmation, journal and recovery: a crash before or after the
decision recovers to one whole release, and rollback is the ordinary offline
rollback. A check-only call reports without planning. The running program is
not claimed updated: the result requires a restart. PkgManager's **Update
apkg** runs the same call from its DOS worker, for its own file and the
signed source shown in its window; the plan appears in the usual confirmation
window, and other PkgManagers running from the same drawer refuse the update.

Two cases refuse rather than guess. An `ENVARC:arospkg/self-update.json` from an
arospkg self-update needs that arospkg to settle it. A recorded copy in
`ENVARC:arospkg/copies.json`, such as `C:apkg`, lives outside the root, so its
update needs the multi-participant protocol below. Afterwards, a client file
that the upgrade kept as an edit is reported as a conflict.

## Multi-root self-update contract (not enabled)

The operation is `self-update` with required feature `self-update-v1`.
Its approved plan binds the exact signed release, managed home/root and every
explicitly associated executable copy, their current hashes, replacement hashes,
local backup/stage locations, required restart/deferred activation and trust
policy. Associations come from recorded user choice; finding a matching filename
is not ownership. The coordinator uses this same journal schema and decision
rule, not a parallel self-update journal implementation.

For one volume, the coordinator retains all old/new bytes and writes intent
before touching any executable. For multiple roots/volumes, each participant
first durably records its identity, local retained bytes and coordinator
reference. Locks are acquired in a stable canonical physical-root order; failure
to acquire all releases them without activation. Every participant must expose
pending coordinator recovery to ordinary clients. Unknown required features
block mutation. An unreachable participant/coordinator is NEEDS_RECOVERY, not
permission for that root to start a conflicting operation.

No executable activation begins until every participant has prepared and the
coordinator decision is durable. Before decision, recovery discards preparation
and preserves existing executables. After decision, recovery only rolls forward
from verified local bytes; it records per-file actual hashes and replacement
outcomes and publishes final managed records only when the declared participant
set is settled. A program still held open by the OS may require restart; the
result states deferred activation and cannot claim the running program was
updated. A handler refusing atomic replacement cannot be bypassed by deleting
an executable. A subsequent rollback is a separately authorized common plan,
not an implicit reversal of a committed coordinator decision.

Migration first inventories `ENVARC:arospkg/self-update.json`, copies associations,
managed-home package transactions and `.old`/`.new` siblings together. It either
settles the old recovery model before common cutover or translates a fully
validated, quiescent participant set while retaining originals. pkg's POSIX
staging/Windows `previous.exe` has no equivalent durable JSON intent; absent
identity/hash evidence stays unknown and requires diagnosis rather than guessed
activation. Imported restart arguments and task pointers remain inert.

The multi-root extension must implement/fault-test preparation on each
participant, loss of one volume, held executables/restart, coordinator and
participant interruption, interrupted recovery again, concurrent updates and old
journal import. Until then, recorded copies refuse, and the inherited
arospkg self-updater is not used by the fusion build.

The implemented `changes` action extends this same journal to removal, repair,
upgrade, rollback and multi-package installation; see the
[participant protocol](operations.md#one-journal-multiple-participants). The
same action carries [system packages](system-packages.md#execution-and-journal),
whose files are placed after the decision and recovered forward only.
Old initialization/install records remain recoverable.
