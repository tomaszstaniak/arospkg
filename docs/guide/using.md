# Using apkg and PkgManager

Install programs with apkg in the Shell or PkgManager on the desktop, start them, keep them up to date and remove them. This guide describes **apkg 1.1** on AROS x86_64 ABIv1 (mainline), ABIv11 distributions and the Raspberry Pi (aarch64 ABIv1). The commands, the JSON output and the exit codes are those of arospkg 0.8.8, so most of it applies to 0.8.8 too. What differs is in [Coming from arospkg 0.8](../../README.md#coming-from-arospkg-08).

## Install apkg

[Choose the archive for your CPU and ABI](../../README.md#downloads), unpack it and double-click **Install**. It puts `apkg` in `C:` and PkgManager in `SYS:Tools/PackageManager`, and sets up `SYS:Packages`. The [front page](../../README.md#install) has the steps. To update an apkg you have, see [Updating apkg itself](#updating-apkg-itself).

Click **Install** at the end of a row in PkgManager to install a program. The [PkgManager section](#pkgmanager) describes the window.

### Applications from arospkg 0.8

Listing, searching and checking read what arospkg 0.8 installed, and change nothing. The first change asks:

- **Import** goes on managing the applications where they are. No program, setting or icon is moved and nothing is downloaded. If it is interrupted, the next command finishes it.
- **Not now** leaves them to arospkg 0.8, in the Shell, in PkgManager and for ARexx. `apkg import`, or **Settings > Set up AROS Packages...**, imports them later.

A script cannot be asked: its first change imports them. Type `apkg import --later` before it when arospkg 0.8 is to stay in charge.

## Find and install a program

```text
apkg search calculator
apkg show zunecalc
apkg install zunecalc
```

`show` tells you what it needs before anything is downloaded. After an install, apkg prints where the program is, the command that opens its drawer, and any notes its author left:

```text
Installed zunecalc 1.0
  Location: SYS:Packages/zunecalc
  Open folder: apkg open zunecalc
```

`apkg open zunecalc` opens that drawer in Wanderer. In PkgManager, select the package and press **Open folder** under the list. With `--root`, the printed command carries the same root, so it can be copied as it is.

### Choose the drawer

Programs go to `SYS:Packages`. To put one elsewhere:

```text
apkg install wordcraft --to Work:Text
apkg install wordcraft --to Work:Text --remember
apkg place --category office Work:Office
apkg place --default Work:Programs
apkg place
```

`--to` is for this installation; with `--remember` it also becomes the rule for that program. `place` sets rules: for a program (`apkg place wordcraft Work:Text`), for a category and for all others. The more exact one is used, and `--to` before all of them. Without a name `place` shows the drawers in use and the rules. `--forget` takes a rule back.

A rule is for new installations. A program that is installed stays where it is, also when it is updated. `list`, `verify`, `run`, `upgrade`, `rollback` and `remove` find it by name in any of these drawers. When its volume is not available, apkg says so and changes nothing. `apkg place --help` has all the forms.

### What a package needs, recommends or replaces

`apkg show` lists a package's relations with their state here:

```text
  recommends:   limpet >= 0.4.1 -- full-screen front end with colours, scrollback and a clean exit; Bishop also runs in a plain Shell. not installed; the catalogue has 0.5.0 (apkg install limpet)
  replaces:     hardcode: installed: installing this package removes it (files you changed are kept)
```

When an install changes more than the package you named, apkg shows the plan first and asks:

```text
Plan
  1. install bishop 0.3.0-test2-aros3
  2. remove (replaced) hardcode 0.3.0-test1-aros3 -- replaced by bishop; files you changed in it are kept
Go ahead? [y/N]
```

- A package it needs is installed first, from the same catalogue, for this
  system, and recorded as installed because another needs it. Installing it
  by name later records it as yours.
- A package it replaces is removed after it, as `apkg remove` removes:
  files you changed or added stay where they were.
- A conflict, either way, refuses the install and says which package to
  remove first. Nothing is removed for you.
- A recommendation is only shown. Install it yourself if you want it.

In a script there is nobody to answer, so such a plan needs `--yes`; without it apkg changes nothing and exits with 5. `apkg --dry-run install` shows the plan and the files; `--json` gives the plan as one object (`ok`, `refusal`, `steps` with `action`, `id`, `version`, `note`, and after a run `done`, `result`, `error`). Each step is its own transaction: if one fails, the steps before it stay done and apkg lists which ran. A replacement is recorded before it starts; if it is interrupted after the new package is in, the next apkg that changes anything in that root removes the old one and says so.

`apkg remove` refuses a package that another installed package needs, and names it. Remove that one first. A package installed only because another needed it stays installed when that one goes; `apkg show` no longer lists anything that needs it, and you remove it yourself if you want.

What apkg does not do: install a library, a command or a font that a program needs from the system (those are requirements, which `show` checks); upgrade a dependency that is too old (it says which `apkg upgrade` to run); or treat a replacement as the old package for others that depend on it.

### Testing and Experimental releases

An author can say that a release is not finished yet: *Testing* is meant to become the next stable release and wants users who report problems, *Experimental* may not work at all. A release without such a mark is *Stable*. `search` and `show` say which one it is, and the package manager takes a Stable one unless you ask for another:

```text
apkg search --maturity experimental
apkg show owb
apkg install --experimental owb
apkg install --testing owb
```

`--testing` accepts Testing and Stable releases, `--experimental` all three; the newest of them is installed. When a program has only an Experimental release, `apkg install owb` installs nothing and prints the command that would.

Updates follow what you have. A Stable program is updated to Stable releases only. An Experimental one gets newer Experimental, Testing and Stable releases, whichever is newest, and a Testing one Testing and Stable releases. Once a Stable release has replaced it, the program stays with Stable ones. To try a further release of a program you already have, use `apkg upgrade --experimental owb` or `--testing`; `apkg rollback owb` returns to the one before. To go back to Stable without waiting for a newer one, remove the program and install it again.

## Programs from AROS Archives

[AROS Archives](https://archives.arosworld.org) holds the uploads of many authors. It is off at first. Turn it on in PkgManager under **Settings > Preferences...**, or in a Shell:

```text
apkg sources enable "AROS Archives"
apkg update
apkg search ghostscript
```

Its archives are then listed beside the packages of your other sources, with the source named. `apkg sources disable "AROS Archives"` takes the list away again; what you installed from it stays and can still be checked and removed.

These archives are not packages. Nobody signed them, so nothing confirms who made one, and they do not say how finished a program is. apkg shows that before an installation and waits for your answer. It computes the SHA-256 of the archive when it downloads it, which later tells whether the files changed, not who wrote them.

```text
apkg show dirtree
apkg install dirtree
apkg download dirtree
apkg extract dirtree
```

- `install` unpacks a ZIP or LHA archive for this system into a drawer of its own, records its files, and gives the program the same `verify`, `rollback` and `remove` as any other. Files you added or changed are kept.
- `download` saves the archive in the current drawer, `extract` unpacks it there into a new drawer; `--to` names another one. Use them when `install` refuses: an archive with its own installer, one that wants files in system drawers, one for another system, or one whose names cannot be written on this system. apkg never starts an installer it finds in an archive and never puts files in system drawers.
- `run` works when it is clear which program is meant. With several programs in the archive, use `apkg open` and start the one you want.

When AROS Packages and AROS Archives have a program of the same name, the name alone means the package of AROS Packages, and `archives/dirtree` the archive. One never replaces the other by itself: remove the installed one first if you want to change over.

A newer upload is shown by `outdated`. It is installed when you ask for it with `apkg upgrade <id>`, never by `upgrade --all`.

## Start a program

```text
apkg run folio
apkg run folio Work:Docs/manual.pdf
apkg run grep -c TODO Work:notes.txt
apkg run --check grafx2
```

A package that says how it is started can be started by name, from the Shell or with **Run** in PkgManager. There are two kinds:

- **Workbench programs** start exactly as a double-click on their icon
  starts them: with the stack and tool types set in the icon, in their own
  drawer. You do not need to type `Stack` first. Files after the name are
  passed as if you had dropped them on the program (Folio opens the PDF).
  apkg says `Started folio from its icon (stack 8388608 bytes from
  Folio.info)` only once the program's process has appeared; if it does
  not appear within 20 seconds, apkg says so instead of claiming success.
- **Shell programs** run in your Shell window, in the directory the package
  names, with the words after the name as their arguments. apkg returns
  the program's return code, so `apkg run grep ...` can be used in scripts.
  PkgManager starts them in a console window of their own.

`apkg run --check <id>` says whether and how it would start, and why not, without starting anything (return code 0: it can be started, 5: it cannot). `--json` gives the same as one JSON object.

Before starting, apkg checks the drawer's description, that the program is there, that it is built for this machine (a description can be wrong, so the program file itself is checked too), that a Workbench program has its icon, and that the libraries the package names are present. It refuses with the reason: *it does not say how to start it* (use Open folder: older packages and many archives from AROS Archives say nothing about starting), *its program X is missing*, *built for another system*, *a Workbench start needs the program's icon*, or *this machine does not have X.library*.

The description is the file `application.json` in the program's drawer. It travels with the drawer, so a drawer you unpacked or moved yourself starts by path, without any installation records:

```text
apkg run "Work:My Apps/Folio"
```

## Keep things up to date

```text
apkg update
apkg outdated
apkg upgrade zunecalc
apkg upgrade --all
apkg self-update --check
apkg self-update
```

`update` refreshes the catalogue and ends by saying how many installed packages have updates, and what the new catalogue brought for this system, with the commands that list them:

```text
Updated the package catalogue: 110 packages for this system
2 updates available for installed packages. See them: apkg outdated
New applications (2): ferail, zgloom (back)
New build for this system (1): grafx2
Updated in the catalogue (3): limpet 0.4.0 -> 0.4.1, folio 0.4.1 -> 0.5, xrick 050500 -> 050500-aros1
Full list: apkg recent --since-last-update
```

See [What is new](#what-is-new) for what each line counts.

`outdated` lists them: the installed version, the version the catalogue offers, and the state. Nothing is downloaded to make the list; it compares your installed packages with the catalogue `update` last fetched, and says when that was:

```text
Updates for installed packages
Catalogue updated 2026-10-11 10:50
  Package  Installed      Available      State
  upa      1.0-aros1      1.1-aros1      update available
  upe      1.0-aros1      1.1-aros1      update blocked
    this system does not provide what the newer version needs: foo.library
```

An *available* update can be started now. A *blocked* one exists but cannot be installed on this machine: the newer build is for another CPU or ABI, a library it requires is missing, or the catalogue has no checksum for it. Neither is a promise that the upgrade will succeed: whether a file you changed would be overwritten is found by the upgrade's own preview, which needs the new archive (`apkg --dry-run --fetch upgrade <id>` shows it).

`outdated --all` lists every installed package and its state, including those that cannot be compared: installed newer than the catalogue (apkg never goes back to an older version), versions it cannot order, a package the catalogue no longer lists, one it lists only for another target, or several entries for the same target. Each comes with the reason.

`outdated --json` prints the same answer as one JSON object and nothing else, for scripts and other programs. Its fields: `catalogue` (`state` `ok`, `missing` or `unreadable`, `updated`, `stale`), the counts `installed`, `newer` (updates found), `ready` (can be started now) and `blocked`, and `packages`, one object per installed package with `installed_version`, `available_version`, `state`, `newer`, `requirements` and `reason`.

Exit status of `outdated`: 0 when the check ran, with or without updates; 10 when there is no catalogue or it cannot be read (run `apkg update`); 5 when it was given a package name. A catalogue older than two weeks is reported as such, because an empty list then says little.

`upgrade` installs a newer version of a package, or a newer packaging revision of the same version, and keeps files you changed. Versions are compared as numbers (1.10 is newer than 1.9) when they consist of numbers and dots, optionally with one `-testN`, `-previewN` or `-rcN` tag and a `-rN` rebuild tag (0.9.0-test2-r2, 0.9.0-test4 and 0.9.0 come in that order); apkg refuses an older version and any version it cannot order, and says why. `rollback` returns a package to its version before the last upgrade, whatever else you installed or upgraded since; files you added or changed stay, and a second `rollback` goes forward again.

An upgrade replaces the contents of the package's drawer: the new revision's files, every file you changed or added, and every drawer the installed revision had no file in (one you or the program made, even an empty one). The drawer itself stays, so a Shell path or an assign that points to it, such as the one a package startup script adds, keeps working after an upgrade or a rollback. Quit the program before you upgrade it: a program running through the upgrade keeps the code it loaded until it is started again; apkg says so when it finds the drawer in use.

`upgrade --all` first prints the plan: every update it will install and every one it skips, with the reason. Then it upgrades the packages one after the other, each exactly as `apkg upgrade <id>` would, and reports each. Each package is its own operation: one that fails, for example because a file you changed would be overwritten, is left as it was and the others continue. The group is not undone as a whole. apkg stops before the next package only when you cancel or when a package's files fail their check, and at the end it sums up what was updated and what was not. `apkg --dry-run upgrade --all` prints each package's dry run and changes nothing. Its exit status is 0 when every planned upgrade succeeded (or there was nothing to do) and 10 when any failed or was stopped; the dry run exits with 10 when any package's dry run failed.

## What is new

`apkg update` compares the catalogue it fetched with the one this machine had before, for this system (its CPU and ABI) only:

- **new application**: the catalogue had no entry with this id at all.
  Marked *back* when the catalogue first published it before your previous
  update: it was removed and has returned;
- **new build for this system**: the catalogue listed the application,
  but not for this system; now it has a build you can install;
- **updated**: the build for this system has another version or revision.
  This is not counted as a new application.

A new build for another CPU or ABI is not news here. Updating again with no change in the catalogue reports nothing new. A failed or cancelled update changes neither the catalogue nor the record of the last update. When this machine had no catalogue before, or the catalogue now comes from another address, nothing is called new: the summary lists the catalogue's five most recent additions instead and says why.

```text
apkg recent
apkg recent --days 14
apkg recent --since 2026-10-01 --builds
apkg recent --since-last-update
apkg recent --json --limit 0
```

`recent` lists the applications for this system that the catalogue added or updated most recently, newest first. An application is listed by the day the catalogue first published it, labelled *added*, or, when the version it lists now came later, by the day that version was published, labelled *updated*. So an application added a year ago with a release last week is near the top. The dates belong to the catalogue: they are not the day your machine fetched it, and a new review or a changed description does not move them. An application whose build for this system came later than the application itself is a new build, listed by that build's date and only with `--builds`, where it is labelled. A catalogue fetched by a client before 0.8.8 and not refreshed since may lack the dates of versions; then only additions are listed. Applications the catalogue gives no date for are counted and not listed; a catalogue made before apkg 0.6 has no dates at all.

- `--limit N`: at most N rows (default 10; 0 lists all).
- `--days N`: published in the last N days, today included, by this
  machine's date.
- `--since YYYY-MM-DD`: published on or after that date. Not together with
  `--days`.
- `--builds`: also new builds for this system of older applications.
- `--added`: only new applications, not new versions of older ones.
- `--since-last-update`: what the last successful `apkg update` found, as
  above, in full. `--limit N` keeps N rows of each kind. If the catalogue in
  use is not the one that update fetched, it says so instead of listing.
- `--json`: one JSON object and nothing else: `schema` (1), `mode`
  (`recent` or `last-update`), `catalogue` (the address the last update
  used), `refreshed`, `compared_with`, `first_catalogue`, `first_reason`,
  `counts` (`new_applications`, `new_builds`, `updated`, `recently_added`,
  `unknown_dates`), and `items`, each with `id`, `kind`
  (`new-application`, `new-build`, `updated`, `recently-added`),
  `returned`, `version`, `revision`, `old_version`, `old_revision`, `arch`,
  `abi`, `first_added`, `app_first_added`, `updated` (the day the
  catalogue published the version it lists now; `""` when it does not
  say), `installed` and `summary`. A row of `apkg recent` with kind
  `updated` has an empty `old_version`.
  `--since-last-update` adds `recorded` and `current`.

Exit status of `recent`: 0 when it answered, also with nothing to list; 10 when there is no catalogue, or for `--since-last-update` when no update was recorded or the catalogue was replaced since; 5 for a wrong combination of options.

### Similar projects

`apkg discover WORDS` asks a project index which projects resemble a name or a few words of description. It can answer whether something like it exists for another Amiga system. The rows are links to the projects' pages. They are not packages, and apkg installs none of them.

apkg knows no index of its own and sends nothing until you name one:

```
SetEnv SAVE APKG_DISCOVER "https://example.org/search?q={searchTerms}"
apkg discover paint program
```

`{searchTerms}` is where your words go. They are sent to that address only. `--service ADDRESS` asks another index once, and `--json` prints the rows for a script. In PkgManager it is **Catalogue > Similar projects...**.

### Listed, Reviewed and runtime tests

`apkg show <id>` says what has been checked about the build it describes:

```text
  status:       Reviewed -- the catalogue's automatic checks passed for this archive (suite 1, 2026-10-14): metadata, download, archive, paths, layout, cpu. Not decidable from the files: abi
  runtime tests: AROS One 1.3 x86_64/v11, QEMU (KVM), 2026-09-29: passed (install, start, remove) -- window open after 15 s
  added:        2026-09-29
  catalogue:    https://raw.githubusercontent.com/tomaszstaniak/arospkg-index/main/index-v3.json
```

- **Listed**: the entry is published. Its download is still checked against
  its size and SHA-256 before anything is installed, as for every package.
- **Reviewed**: the catalogue's automatic checks passed for exactly this
  archive and this entry: the entry's metadata, the downloaded size and
  SHA-256, a readable archive, safe member names that cannot overwrite one
  another, the drawer, icon and program the entry names, and the CPU its
  programs were built for. The ABI cannot be read from the files and is
  never guessed. Nobody installs or starts the program for this.
- **Runtime tests** are a separate record: someone installed and started
  these very bytes on the system named, on that date. A new archive starts
  without any. None recorded means nobody recorded one, not that it fails.

Neither is a reason to refuse an installation, and apkg asks for no extra confirmation for a package nobody has started.

### Ctrl-C, redirection and terminals

Ctrl-C stops an install or upgrade while that is still free: during the download, or right after the archive has been verified. Once files are being changed it is not acted on; the operation finishes, and apkg says that the Ctrl-C came too late to stop it. `upgrade --all` then stops before the next package, and exits with 10. Ctrl-C during `apkg update` stops the download and keeps the catalogue you had. (On mainline AROS the TCP stack itself breaks the transfer on Ctrl-C; apkg reports that as a cancel too.) A command that was stopped can simply be run again.

Output redirected to a file (`apkg outdated >RAM:updates.txt`) is plain text, as is output with `--plain`. In a terminal that tells apkg what it can show, such as Limpet, apkg uses colour and wraps to the window; in the standard Shell window it prints plain text. Commands apkg prints for you to copy carry your `--root`, quoted when needed.

### Updating apkg itself

`apkg self-update` updates apkg and PkgManager to the latest stable release and keeps the previous files as `.old`; `--check` only says what is installed and what is available. In PkgManager, **Project > About...** and **Update apkg** do the same. A copy such as `C:apkg` is updated with the installation you tie it to: apkg asks once, or takes `--drawer` or `--apkg-only`. When the latest release has no archive for your machine, `--check` says so and nothing changes. [Updating apkg](../self-update.md) has the details.

When the system brought apkg (a snapshot, or a distribution made with the Distribution Kit), `C:apkg` belongs to the system and self-update leaves it alone. `apkg install apkg` then installs a newer one as an ordinary application, and the system's apkg and PkgManager start that one. It is updated, rolled back and removed like any other program; when PkgManager updates it, start PkgManager again to use the new version. `apkg --system <command>` runs the system's own.

If arospkg 0.8 replaced the `C:apkg` of such a system, `apkg self-update --repair` puts the system's file back. It does so only when the copy it finds is exactly the file the system installed. PkgManager offers the same when it starts.

## Check the installed files

```text
apkg verify folio
```

compares every installed file with what was installed: as installed, changed locally, missing, or in the drawer without being the package's. It repairs nothing. In PkgManager, **Verify** in the Package menu does the same; the result is on the **Details** tab of the package's page.

## Remove

```text
apkg remove zunecalc
```

Files you changed, and files apkg did not install, are kept; apkg lists them, and so does PkgManager after **Remove** (on the package's page and in the Package menu).

### Downloads and history

apkg keeps one way back for every application. It also keeps the archives it downloaded, so installing a program again after removing it needs no second download; apkg then says **Using cached archive**. The archives may take up to 128 MiB together. When they need more, the ones you have not used for the longest time are removed first.

```text
apkg cache                see how much space the archives take
apkg cache --limit 256    let them take up to 256 MiB; 0 keeps none
apkg cache --clear        remove them all
```

In PkgManager the same is in **Settings > Preferences > Downloads**.

`apkg prune` removes the archives and every stored file that nothing needs any more. `apkg rollback` works after both.

## PkgManager

### The window

- **Left column**: a **Search** field and, under it, a list of views:
  **All applications**, **Installed**, **Updates**, **New and updated** and
  **Last refresh**, then the categories of the catalogue. One row is chosen
  at a time: a view, or one category. When installed packages have
  updates, their number stands beside **Updates** as a small coloured
  badge. `Run PkgManager --updates` opens the window on that view.
- **Right**: the name of what is listed, as a heading, and beside it
  **Installed only**, which narrows the chosen view or category to what is
  installed (the installed games, for example). At the end of that line,
  **Update all...**, shown while an update can be installed, and
  **Refresh**, which fetches the catalogue. Then the packages.
  Each row has the package's icon (when it has one), its name, its summary
  (cut with "..." when the list is narrow) and, at the end, a small button
  that says what a click does: **Install** for a package that is not
  installed, **Run** for an installed one, **Update** for an installed one
  with a newer version or revision that can be installed.
  With more than one software source, or when some release is not Stable, a
  line above the list has filters: **Release**, **Source**, and **Archives
  for other systems**, which lists those of AROS Archives that can be
  downloaded but not installed here. A Testing or Experimental release has
  the word after its version.
- **Under the list**: the selected package, with its name, version, state
  and size, and a line for whatever needs attention, such as an available
  update. **Open folder** is there for an installed package, and
  **Details...** for every package.
- **At the bottom**: one status line with the catalogue's date, whether
  updates are available, and what the list shows. A progress bar with
  **Cancel** appears while an operation runs.

### A package's page

**Details...**, or a double click on a row, opens the package's page in the
same window. **Back** returns to the list.

- The header has the icon, the name, the summary, a line with the version,
  state, size and category, and the main button (**Install**, **Run** or
  **Update**). For an installed package, **Open folder** and **Remove**
  are under it. An archive of AROS Archives has **Download...** and
  **Unpack...** there. When a newer Testing or Experimental release exists, a
  button with its version is there too; it shows what changes and asks before
  it installs it.
- When the package has screenshots, they are shown in a strip under the
  header. **Previous** and **Next** move through them; each can have a
  caption.
- **About** has the notes from the package, what it needs, recommends,
  conflicts with and replaces, with the state of each, its source address
  and when the catalogue first published it.
- **Details** has the location, how the package starts, whether it runs on
  this machine, the requirements probed here, the status (Listed or
  Reviewed) and the runtime tests recorded for this archive, the
  catalogue's address, and the result of the last **Verify**.

### The menu

- **Project**: **About...** and **Quit**. The About window has
  **Update apkg**.
- **Catalogue**: **Refresh** (Right Amiga+U) fetches the catalogue;
  **Update all...** updates every application that can be. Both are also
  buttons above the list. **Similar projects...** asks a
  [project index](#similar-projects) you chose.
- **Package**: **Details...**, **Install**, **Install in...**, **Update**,
  **Run**, **Roll back**, **Verify**, **Open folder** and **Remove**, for the
  selected package. **Install in...** asks for the drawer, and whether it is
  for this time, this program, its category or everything.
- **Settings**: **Preferences...** has the software sources, and the space
  downloaded archives may take;
  **Install locations...** shows where applications are and go;
  **System Updates...** says whether a newer system exists;
  **Set up AROS Packages...** adds that source, and imports the applications
  of arospkg 0.8.

### What it does

- When PkgManager starts and there is no catalogue, or the catalogue is
  more than two weeks old, it fetches the catalogue by itself.
- **New and updated** lists the 25 applications for this machine that
  were added to the catalogue or got a new version most recently, newest
  first; the same list as `apkg recent --builds --limit 25`. **Last refresh** lists what the last
  catalogue update brought, as `apkg recent --since-last-update`. In both,
  the summary starts with the kind of news in bold: *added*, *updated* or
  *new build* with the catalogue's date, *new* or *back*. After **Refresh**
  the status line says how many new applications, new builds and
  updates it found. A catalogue without dates, or no recorded update, is
  said as such, never shown as "nothing new".
- **Install**, **Update**, **Roll back** and **Remove** show what will be
  done and wait for your confirmation. **Roll back** returns the selected
  application to its version before the last update. **Remove** refuses a
  package another one needs, and says which.
- **Update all...** lists what it will update, with the installed and the
  new version, and what it leaves out, with the reason. Then it updates them
  one after the other, as `apkg upgrade --all` does. One that fails stays as
  it was and the others continue. **Cancel** stops before the next one. The
  status line then says what was updated and what was not.
- Downloads, checks and starts run on a worker process, so the window
  keeps answering; **Cancel** stops a download.
- Without a catalogue, or with one that cannot be read, PkgManager still
  lists what is installed, and Run, Open folder, Verify, Roll back and
  Remove still work.

### Pictures

A package can have an icon and up to six screenshots.

- The catalogue names one archive with the icons of all its packages, which
  PkgManager fetches together with the catalogue, and screenshots for each
  package, which it fetches the first time that package's page is opened.
  Each file is checked against the size and SHA-256 the catalogue states.
- A distribution can supply its own in `SYS:Packages/media/<id>/`. They are
  shown for every package the catalogue has no pictures for: `icon.png`
  (64x64), `icon-small.png` (24x24), `1.png`, `2.png` and so on
  (screenshots, at most 640x400) and `captions.txt` (line N is the caption
  of screenshot N). `tools/make-media.py` in the source repository makes
  them from ordinary PNG or JPEG files, on a computer with Python and
  Pillow:

  ```text
  python3 tools/make-media.py folio --icon folio.png --screenshot shot1.png --caption "Two pages side by side" media
  ```

  The last argument is the media drawer; the files go into `media/folio/`.
- PkgManager reads PNG files itself (8-bit truecolour, not interlaced) and
  does not need the picture datatype for them. A package without pictures
  is listed with text only, and no operation depends on pictures.
- [RFC 0003](../rfc/0003-storefront-metadata.md) has the file names, sizes
  and catalogue fields.

### Links and ARexx

- Web addresses (`http://` and `https://`) that PkgManager shows, in
  About, in a package's details, in confirmation windows and in messages,
  are links inside their sentence. Click one to pass it to the browser
  chosen in Prefs/OpenURL. Dragging over text selects it and opens nothing.
  The right mouse button on a link offers **Open link**, **Copy link
  address** and **Copy selected text**. With the keyboard, activate the
  text with Tab, go from link to link with the Left and Right cursor keys,
  open with Return, copy with Right Amiga+C and leave with Tab.
  A long address is shortened on screen only; its bubble help shows it
  whole, and copying and opening use it whole. Addresses from the
  catalogue's fields are used exactly as written; in a package's notes an
  address ends before a final `.`, `,`, `:`, `;`, `!`, `?` or `'`, unless
  it is written as `<address>`.
  Without a browser set up, or without openurl.library, a click says so and
  copying still works. An address with `'`, `*`, `;` or `$`, or one longer
  than 480 characters (OpenURL hands it to the browser on a Shell line, and
  the AROS Shell takes at most 512 characters) can only be copied, at any
  length. Other addresses (`ftp://`, `mailto:`) stay plain text.
  [Screenshots](../screenshots/links/).
- PkgManager's ARexx port (`PKGMANAGER`) has `RUN <id>` and `VERIFY <id>`
  besides the earlier commands; see [the ARexx page](../arexx.md).

## When a download does not match the catalogue

apkg checks the size and SHA-256 of a download before it uses it. One that fails is deleted at once and nothing is installed. To keep it for diagnosis, repeat the installation with `--keep-rejected`:

```text
apkg --keep-rejected install folio
```

apkg then prints where the file is, its size, the expected SHA-256, and the one it has in two separate reads: when these two differ, look at the disk or its driver. The file is still not used, and the next installation downloads again.
