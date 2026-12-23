# Where apkg keeps its data (layout 2)

A root's own state stays where it always was, in `ROOT/.apkg/state`. Every
other file apkg keeps for a root (its journal, retained history, local source
state, identity record, object and archive stores, and PkgManager's cache) is
kept in one technical drawer per volume, not beside the root.

```text
VOLUME:                      the home anchor (normally the volume's top)
  .apkg/                     the home
    layout                   "apkg-layout-2": this drawer is a layout-2 home
    state                    only if VOLUME: itself is a root (a managed system)
    roots/
      <root_id>/             one per root whose data lives here
        root                 binding: the root's path below the anchor
        transaction/         the active journal (was ROOT.apkg-transaction)
        prepare.<op>/        a private journal draft (was ROOT.apkg-prepare.<op>)
        history/<id>/        retained transactions (was ROOT.apkg-history.<id>)
        sources/             local source state (was ROOT.apkg-sources)
        identity             renewal record (was ROOT.apkg-identity)
        objects/ archives/   default stores (were ROOT.apkg-objects, -archives)
        pkgmanager/          PkgManager's cache (was ROOT.pkgmanager)
        icons/               which drawer icons (ROOT/<name>.info) apkg made, by SHA-256
  Packages/                  an applications root
    .apkg/state              its state, as before
```

## The home

The home of root R is `A/.apkg`, where the anchor A is the first of these
drawers whose `.apkg` holds the file `layout`: on AROS R itself, then each
drawer above it up to the volume's top; on a host R itself, then its parent.
Without such a marker the anchor is the volume's top on AROS and R's parent
on a host. The home is on the volume of every root it serves, so journal
publication, archiving to history and payload publication stay renames
within one volume. A host tree that becomes a volume (the Distribution Kit's
tree) is declared an anchor by creating `TREE/.apkg/layout` before its roots
are made.

## Identity

A root's data drawer is named by its `root_id`, the identity in its state.
The state names it, so a renamed or moved root drawer keeps its data, and a
volume renamed or reached through another assign or spelling finds the same
drawer. Before a root exists, the plan that creates it carries its new
`root_id`, so the journal of an initialization is already in that root's
drawer. The binding file `root` records the root's path below the anchor
(`""` for the anchor itself); it is used only where the state cannot name
the drawer:

- the state is missing or unreadable (an interrupted initialization, damage):
  the drawer bound to the root's path, if exactly one is, holds its journal;
- the drawer the state names is missing but one bound to the root's path
  exists (a renewal interrupted between its state and its drawer): that one
  is the root's and is renamed to the state's identity before any change;
- the state's drawer is bound to another path whose root still carries the
  same identity: this root is a copy, and changes are refused until
  `apkg root-renew` gives it an identity of its own. If the bound path no
  longer holds that root, the root was moved and the binding is rewritten.

Paths are compared case-insensitively on AROS. Renewal moves the drawer
`roots/<old>` to `roots/<new>` when the root owns it (the binding names the
root's own path), and starts a new drawer when the old one belongs to the
original of a copy on the same volume.

## Telling states apart

| Seen | State |
|---|---|
| no `ROOT/.apkg` | absent (or legacy, with arospkg 0.8's `db`) |
| `ROOT/.apkg/state` readable | ready (pending with an active journal) |
| `ROOT/.apkg/state` with a body field `layout` other than `"2"` | unsupported |
| `ROOT/.apkg` without `state`, with `layout` (an anchor) and no drawer bound to ROOT | absent: the home holds only other roots' data |
| the same, with a drawer bound to ROOT holding `transaction` | pending (initialization to recover) |
| the same, with a drawer bound to ROOT and no journal | invalid (its data exist, its state is gone) |
| `ROOT/.apkg` without `state` and without `layout` | invalid, as before |

A damaged installation is never taken for a fresh one: only an anchor with
no data bound to the root is absent.

## The earlier layout

A root whose state has no `layout` field keeps the earlier layout: its
journal, history, sources, identity, stores and cache beside it, as
`ROOT.apkg-*` and `ROOT.pkgmanager`. This engine reads and changes such roots
there and does not move them. New roots (initialization, `apkg setup`, the
Distribution Kit) get layout 2: their state carries `"layout":"2"`.

An engine that predates layout 2 refuses a layout-2 root: it accepts only
the state fields it knows, so the `layout` field makes it report the root as
unsupported before it reads or writes anything, and it never looks for a
journal in the home. The anchor's `.apkg` without `state` is an invalid root
to it, which it also refuses to change.

One case is not refused: an initialization of a root other than the
anchor that was cut off before its commit leaves a journal in the home but
no `ROOT/.apkg` yet. An earlier engine then sees a drawer without a root and
initializes it in the earlier layout; this engine accepts that root and
leaves the cut-off journal's drawer unused. Nothing of the user's is lost
(an initialization places no files).

## Setting a root up on another volume

`apkg root-export ROOT HOME STATE` writes into `HOME`, the home of another
volume (or a drawer that becomes one), what that volume needs to set the
root up again: `HOME/roots/<root_id>` with the binding, the sources and the
store objects of every file the installed packages list, and the root's
state to `STATE`. System packages are left out of the objects: their files
are the system itself, which the other volume gets as files (an installer
copies them), and `apkg verify` checks them there. It runs under the root's mutation lock, so the state, the
sources and the objects are of one generation, and changes nothing in the
root. Each object is checked against its digest as it is copied; its bytes
come from the store, or, when the store does not hold them (after `prune`,
or a lost store), from the installed file if that still has the digest. A
file with neither is named, and nothing is left behind (the drawer is made
as `roots/.export.<root_id>` and named only when whole; the state comes
last). Not exported: history, journal, drafts, archives, PkgManager's cache
and the identity record. A root with an interrupted change (status 9), a
copy not yet renewed (8), a root of the earlier layout (2) and a destination
that already holds the root (14) are refused.

On the other volume the roots are then renewed (`apkg root-renew ROOT
--if-copied`: without an identity record they get identities of their own)
and the packages are rebuilt from the objects with `apkg repair ROOT --all
--yes`, which repairs every package the committed state lists, one after
another, and stops at the first it cannot repair; `apkg verify ROOT --all
[--strict]` checks them all. The Distribution Kit uses this when a system
installed from its ISO is itself used to install another disk
(aros-snapshots, `System/apkg/Prepare-Target`).

## Kept apart from packages

`.apkg` at a root's top is never package content (schema.c refuses package
paths beginning with `.apkg`), so neither `aros-base` nor any package owns,
copies or removes the home. Operations on one root touch only
`roots/<its root_id>`.
