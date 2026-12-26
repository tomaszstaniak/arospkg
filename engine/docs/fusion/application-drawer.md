# Where an application lies

The rule is that of arospkg 0.8: the drawer named by the manifest's `subdir` is
taken off, and its contents are installed in `ROOT/<name>/`.

    archive      Dockbar.info   Dockbar/Dockbar   Dockbar/Dockbar.info
    installed    Packages/dockbar.info   Packages/dockbar/Dockbar   ...

## How apkg knows the drawer

From the author, not from the shape of the archive. `apkg-build` requires
`subdir` to name the source drawer and puts the manifest into it as
`Package.arospkg.toml`, a name packages cannot use for anything else. The
signed file list therefore says which drawer it was. Formats of packages and
channels are unchanged, and it works for every package already published.

- An application with a single drawer inside `subdir` keeps that drawer.
- A list without the manifest is installed whole.
- A list with files beside the drawer, other than its icon, is installed whole.

The drawer's own comment, date and protection bits are not taken over:
`ROOT/<name>` is apkg's own drawer.

## The state

The entry of such an application has `"placement": {"drawer": "Dockbar"}`. The
descriptor in the entry stays as it was signed. An entry without `placement` is
an application installed by apkg 1.0, with the whole list below `ROOT/<name>`.
Updates, repairs and rollbacks keep what the entry says; nothing moves an
installed application. If a removed 1.0 installation left files in
`ROOT/<name>/<Drawer>/`, a new installation goes back to them.

## apkg 1.0 and such a root

apkg 1.0 knows `placement` only for system packages. It refuses a root in which
an application has it ("the apkg records in this drawer are not valid") and
changes nothing there. That is the safe answer: without the field 1.0 would find
every file missing, and its repair would write a second copy one level deeper.
The refusal covers the applications' root only. `SYS:` is a root of its own, so
1.0 still updates the system, and with it apkg. A root in which everything was
installed by 1.0 and only updated later stays readable by 1.0.

## Files that are there first

| Live file, not owned by the package | Installation |
|---|---|
| no file of that name in the package | kept, not owned |
| the package's own bytes | owned |
| other bytes; `config: preserve` or an icon in the package | kept, and owned |
| other bytes, any other file | refused, naming the file |

Icons (`#?.info`) hold tool types, the stack and a position, so an application's
icons follow the rules of `config: preserve` in updates, repair and verify.
