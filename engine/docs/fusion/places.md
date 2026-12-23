# Where applications are installed

An application is installed in `SYS:Packages` unless the user wants it
elsewhere. The first of these that applies decides:

1. the drawer named with this installation: `apkg install wordcraft --to Work:Text`;
2. the user's rule for the application: `apkg place wordcraft Work:Text`;
3. the rule for its category: `apkg place --category office Work:Office`. A rule
   for `network/misc` goes before one for `network`;
4. the rule for all others: `apkg place --default Work:Programs`;
5. the main drawer, `SYS:Packages`.

`apkg place` alone shows the places in use and the rules. `--remember` with
`--to` makes the choice the rule for that application. `--forget` takes a rule
back. The path names the drawer that will hold the application's drawer:
wordcraft in `Work:Text` is `Work:Text/wordcraft`.

In PkgManager, **Package > Install in...** says where the selected application
would go and why, and takes another drawer for this time, for the application,
for its category or for all others. **Settings > Install locations...** shows the
places and the rules. The ARexx command is `INSTALL wordcraft TO Work:Text`.
Without `TO` it follows the rules.

With `--root` the rules are not used: the command names its drawer.
`--dry-run` shows the place and what chose it and makes nothing.

## What a rule does not do

A rule is for new installations. An application that is installed stays where
it is when a rule changes and when it is upgraded, verified, rolled back or
removed. To move one, remove it and install it again; the files it keeps for
you stay in the old drawer.

The package manager itself (`apkg`) and system packages are not placed.

## A place is a root

A place is an ordinary root with its own state, history and journal
([layout](layout.md)). It gets the trust policy, the target and the sources of
the main drawer when it is made. Later changes follow: a source that is removed,
disabled or enabled in the main drawer is so in its places at once, and
`apkg update` gives them new sources and a changed trust policy. A drawer that
was in use before with a trust policy of its own is refused as a place and stays
usable with `--root`. No record format changes, and a volume with a place on
it can be used with any other main drawer. What an application needs is
installed in the same place, so a place does not depend on another volume.

Refused as a place: a drawer inside the main drawer or inside another place, a
drawer that arospkg 0.8 still manages, one that holds a system, and one with
records that are damaged or an operation that did not finish.

## The two lists

| File | What it holds | Whose |
|---|---|---|
| `ENVARC:arospkg/places` | the rules, lines of kind, name and path | the user's |
| `SYS:Packages/.apkg-places` | the places in use and the names of what is in each | the main drawer's |

The second belongs to the main drawer because everyone who uses it has to find
the same applications, whatever their own rules are. It is a list of where to
look: the records are in the places. It is written after each change, and a
change that was cut off before that is noted by the next one.

## A volume that is not there

An application on a volume that is not available is not taken for one that is
not installed. Commands that name it say where it is and change nothing, and it
is not installed a second time. `apkg place` and `apkg doctor` list the place as
not available; the other applications are managed as before. AROS does not ask
for the disk.

When the volume is gone for good, `apkg place --leave Work:Text` takes the
place off the list. Nothing in it is touched. Installing something there again
brings its applications back into the list.
