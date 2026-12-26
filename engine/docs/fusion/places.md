# Where applications are installed

Applications are installed in `SYS:Packages` by default. The location is chosen
in this order:

1. the drawer named with this installation: `apkg install wordcraft --to Work:Text`;
2. the user's rule for the application: `apkg place wordcraft Work:Text`;
3. the rule for its category: `apkg place --category office Work:Office`. A rule
   for `network/misc` goes before one for `network`;
4. the rule for all others: `apkg place --default Work:Programs`;
5. the main drawer, `SYS:Packages`.

`apkg place` alone lists the locations in use and the rules. `--remember` with
`--to` saves the choice as the rule for that application. `--forget` removes a
rule. The path names the drawer that will hold the application's drawer:
wordcraft in `Work:Text` is `Work:Text/wordcraft`.

In PkgManager, **Package > Install in...** shows the location for the selected
application and the rule that chose it. Another drawer can be used once, for the
application, for its category or as the default. **Settings > Install
locations...** lists the locations and the rules. The ARexx command is `INSTALL wordcraft TO Work:Text`.
Without `TO` it follows the rules.

With `--root` the rules are not used: the command names its drawer.
`--dry-run` shows the location and the rule that chose it.

## Installed applications

Rules apply to new installations only. Changing a rule, upgrading or rolling back
does not move an installed application. To move one, remove it and install it again; the files it keeps for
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

## Volumes that are not available

An application on a volume that is not available still counts as installed.
Commands that name it report its location and change nothing, and it is not
installed a second time. `apkg place` and `apkg doctor` list the place as
not available; the other applications are managed as before. AROS does not ask
for the disk.

If the volume no longer exists, `apkg place --leave Work:Text` removes the
location from the list without changing any files. Installing something there
again lists its applications again.
