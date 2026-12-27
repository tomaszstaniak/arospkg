<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Tomasz Staniak -->

# Native migration

`apkg migrate` turns a root of the classic client (arospkg 0.1 to 0.8) into
one of this engine, on AROS itself. `move` does the whole change and `undo`
goes back; the Install script of the apkg archive uses them. `check`, `copy`
and `register` are the single steps for a copy that keeps every file at its
place and has no signatures.

## Move and undo

```text
apkg migrate move ROOT --policy FILE [--target T] [--address URL] [--yes]
apkg migrate undo ROOT
```

The classic client puts a package's files at `ROOT/<id>/<file>`; a signed
descriptor names them `<id>/<Drawer>/<file>`. The paths differ, so a signed
package cannot adopt the classic files in place. `move` therefore builds a new
root beside the old one, `ROOT.new`, and exchanges the two at the end:

1. The classic root is checked as `check` does. An unfinished transaction, a
   lock or a pending self-update refuses.
2. `ROOT.new` is set up with the policy, and the sources of the address (AROS
   Packages by default) are added. For each installed package the command
   prints what becomes of it. Without `--yes` it stops here with status 16.
3. A package a source offers in the same or a newer build is installed from
   its signed archive. Any other package, and one whose signed build cannot
   be installed, is copied to its old place and registered without a
   signature. The package `arospkg` is left out.
4. The user's files follow. A file the record does not name goes to the same
   place inside the package's drawer. A changed file replaces the delivered
   one when it is a setting (`config`), an icon, or the build is the same;
   otherwise it is put beside it as `<name>.from-0.8`. Drawer icons and
   everything else at the top of the root are copied. Names outside the
   engine's path alphabet, links and special files are listed and stay
   behind in the old root.
5. The old root is hashed again and must not have changed meanwhile.
6. Text in `S:`, `SYS:WBStartup` and `ENVARC:` (and in each `--look-in DIR`)
   that names a drawer of a moved package is listed with the new place.
   Nothing there is changed.
7. `ROOT` is renamed to `ROOT.old` and `ROOT.new` to `ROOT`.

Up to step 7 the old root is only read. The command can be repeated after any
interruption: before the renames it goes on with `ROOT.new`, between them it
does the second one. If `ROOT.old` exists already, it refuses.

`undo` renames `ROOT` to `ROOT.undone` (`.undone-2` and so on when taken) and
`ROOT.old` back to `ROOT`, and lists the packages of the new root that hold
files of the user. It deletes nothing and can be repeated too.

The volume needs room for both roots until the user deletes `ROOT.old`.

Tests: `tests/apkg/test_migrate_move.py`, including a process killed at
increasing moments until one run completes, and each state between the
renames.

## In place: import, and back

`apkg import` (`apkg migrate takeover ROOT`, Import in PkgManager) makes the
applications of a 0.8 root the engine's where they are. No program, setting or
icon moves and nothing is downloaded; 0.8's own records are kept in
`ROOT/.apkg-legacy`. Reading (`list`, `show`, `verify`, `--help`, a preview)
imports nothing. A command that changes something asks first in a Shell where input
and output are both interactive, and in PkgManager. In a script, with redirected
input or output or with `--json` it refuses with exit code 5 until `apkg import`
has been run; `--yes` does not agree to the import. `apkg import` is the consent
itself and can be repeated. "No" is remembered for the Shell, ARexx and
PkgManager alike (`apkg import --later`), and arospkg 0.8 goes on managing the
drawer. An import that was agreed to and cut off is finished by the next command
that changes something.

`apkg migrate back ROOT` gives the records back to arospkg 0.8. It does not undo
what was done to the applications since, so it first lists what was installed,
updated, rolled back or removed after the import and what 0.8 will make of each,
and returns 16 without changing anything. `--yes` goes back all the same. With
no such change it goes back at once. When the engine's records cannot be read
it says that the differences are not known and asks for `--yes`.

Tests: `tests/apkg/test_takeover.py`, `tests/apkg/test_classic.py`.

The [host adapter](legacy-copy.md) remains the rehearsal over signed
artifacts. The native command needs no artifact, mapping or policy.

## Single steps

```text
apkg migrate check ROOT [--json]
apkg migrate copy ROOT NEW-DRAWER --quiescent [--json]
apkg init NEW-DRAWER TARGET POLICY-FILE --yes
apkg migrate register NEW-DRAWER [--json | --confirm DIGEST]
```

Both accept `--legacy-envarc DRAWER` and `--legacy-env DRAWER`, copies of
`ENVARC:arospkg` and `ENV:arospkg`. On AROS the two drawers themselves are
read when no copy is named; on a host they are reported as not inspected.

`check` reads the root and changes nothing. For each installed record it
reports version, revision, CPU, ABI and installation reason, how the files in
the package drawer compare with the recorded baseline (unchanged, changed,
missing, and files the record does not name), and what became of the drawer
icon at `<root>/<id>.info` (as delivered, changed, missing, hash not recorded,
or the user's own icon kept at installation).

`copy` does the same inspection, then copies the whole root into a drawer
that must not exist, in a drawer that must. The original is only read.
`--quiescent` is the operator's statement that no classic client (`apkg`,
PkgManager) runs meanwhile. Inside the copy the classic registry moves from
`db` to `.apkg-legacy/db`, so a classic client no longer takes the copy for
its root, and `.apkg-legacy/inspection.json` records what was found. The
command prints the SHA-256 of that record. The copy is not a common root yet.

`init` is the ordinary command; it makes the copy a common root for the named
target with the named policy.

`register` reads the records under `.apkg-legacy/db/installed` and registers
every package as an [unsigned entry](data-model.md#unsigned-entries-of-a-migrated-installation).
It writes the adoption set to `.apkg-legacy/adoption-set.json` and hands it to
the same plan, preview and confirmation as `apkg adopt-set`: without
`--confirm` it prints the plan and its digest and returns 16; with the digest
it commits. Each record must be for the root's target, its drawer must be named
after the package, and its version must be one the common engine accepts;
otherwise nothing is registered. Every drawer a recorded file is in becomes a directory of the
descriptor. Files whose bytes or mode differ from the
record are kept as the user's; files the record does not name are unowned.
Recorded dependencies between the migrated packages are kept, so removing a
needed package is still refused. Recorded conflicts, replacements,
recommendations and system requirements stay in the evidence only.

A record with launch data gives kind `application`. The named program must be
a valid path inside the drawer. Where the record and the drawer's
`application.json` name a different program or mode, `register` prints both
and chooses neither: the record stays in the evidence, the file stays in the
drawer. Nothing is run.

## What is checked

The root is refused, before anything is copied, when it holds:

- `.pkg`, `.apkg` or `.apkg-legacy` (mixed or already converted);
- `db/lock.owner`, an entry in `db/transactions`, or `db/replace.json`;
- a `self-update.json` anywhere in the root;
- in `ENVARC:arospkg`: `self-update.json` or a `.new` file; in `ENV:arospkg`:
  `self-update.lock`, the `self-update.<nonce>` file the lock is taken
  through, or a `.new` file;
- no installed record, a record that is not schema 1, has fields this reader
  does not know, lacks a file baseline, or whose name, file name and drawer
  do not agree;
- a recorded dependency that is not installed, or a recorded conflict or
  replacement that names an installed package;
- a soft link, hard link or special file, a name that is no
  [payload path](serialization.md#payload-paths), or nesting deeper than 32. The
  refusal names the entry.

Records are read with a reader for JSON as the classic client writes it
(whitespace, numbers, any key order, duplicate keys refused); the engine's own
reader accepts canonical documents only.

The root is read three times and written once. The first pass hashes every
file and compares package drawers with their records. The second pass copies
and hashes what it reads; its inventory digest must equal the first, which
shows that the bytes copied are the bytes inspected. The third pass reads the
copy back and must give the same digest again. The digest covers type, mode,
size, content hash, Amiga attributes and path of every node. Protection bits
and comments are written through the engine's attribute code; file dates are
kept where the filesystem allows and are not part of the digest. An
interrupted or refused copy is left in place and named, and is never reused.

The inventory is a running digest, not a document, so the size of a root is
not bound by the engine's 100,000-token document limit. That limit does bind
the engine's own tree reader: `apkg source-inventory` over a drawer of 9,000
files refuses, one of 7,000 files passes. A package drawer above about 7,690
entries therefore cannot be adopted, installed or repaired by the common
engine today, whatever the migration does.

## Inspection record

`.apkg-legacy/inspection.json` is one canonical JSON document, format
`apkg-legacy-inspection-1`: source and destination paths, the inventory
digest with file, drawer and byte counts, the state of the classic client's
two drawers, the operator's quiescence statement, and one row per package
with the facts `check` prints, the SHA-256 of the original record bytes and
`"authentication":"none-recorded"`. The original records stay in
`.apkg-legacy/db` byte for byte. Paths in the record are local; keep real
records out of public source control.

## Results

Host: `tests/apkg/test_migrate_native.py`, 12 tests over the roots released
arospkg 0.7.4 wrote on AROS (`tests/fixtures/migration/captured-0.7.4-v1`),
including a root of 9,000 added files.

AROS, mainline x86_64 nightly 20261113 (`dos.library` 50.89), 2026-11-16, the
same captured root unpacked in `RAM:` and copied to the SFS system volume:
`check` and `copy` return 0 on both volumes; the copy lists the same files
with the same sizes, protection bits (`s` set, `w` cleared), file comment and
file dates as the original; the registry is under `.apkg-legacy/db`. Refusals
returned 17 (no `--quiescent`), 14 (destination exists), 1 (destination
inside the root), 17 (the copy as a source), 7 (`db/lock.owner`), 9 (the
captured interrupted install) and 7 (`ENV:arospkg/self-update.lock`).

Not run: ABIv11, the Pi, a root written by 0.7.5 to 0.7.8, a root with many
large packages, drawer comments, a full volume, power loss during the copy.

Registration, host only: `tests/apkg/test_migrate_register.py`, 19 tests over
the same captured root (form of the entries, queries, verify, refused repair,
refused replacement by a signed package of the same name, refused policy and
signature for the reserved authority, invalid state forms, removal keeping
the user's files).

Registration on AROS, mainline x86_64 (`dos.library` 50.89), 2026-11-17, the
captured root copied from `RAM:` to the SFS system volume, two boots: `copy`
0, `init` 0, `register` 16 with the plan, then 0 with its digest. `list` and
`info` report no signature, `verify` returns 0 and compares with the recorded
hashes, `repair` returns 17, removing the needed package returns 15, removing
the application returns 0 and leaves the changed and unlisted files. A file
that was given a comment before the copy counts as changed and stays on
removal. Not run on ABIv11 or the Pi.

## Open

These need both maintainers and are proposals until agreed:

- **Takeover** of an unsigned entry by a signed package of the same name: an
  explicit operation whose plan shows the change of authority and needs its
  own approval. Until it exists such a package is refused. Dependencies
  between migrated packages name the reserved authority, so a takeover has
  to say what becomes of them.
- **Protection bits and comments** of migrated files: the unsigned descriptor
  carries no AROS attributes, so a file with a comment counts as changed by
  the user and stays on removal (seen on mainline x86_64). Unusual protection
  bits are expected to behave the same; not checked.
- **Owned placement of the drawer icon** when its bytes are the delivered
  ones. The inspection already reports which icons qualify.
- **Sets above 128 packages**: the limit of `apkg_plan_adopt_many` belongs to
  the importer, which has to split or raise it.
- **The 7,690-entry limit** of the engine's tree reader, above.
- **Copies of the classic `apkg`** listed in `ENVARC:arospkg/copies.json`
  other than `C:apkg` are not replaced by Install.
