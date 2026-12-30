# Using apkg and PkgManager

Install programs with apkg in the Shell or PkgManager on the desktop, start them, keep them up to date and remove them. This guide describes **apkg 1.1** on AROS x86_64 ABIv1, AROS x86_64 ABIv11 and AROS Raspberry Pi AArch64 ABIv1. The commands and options of arospkg 0.8.8 still work; what differs is in [Coming from arospkg 0.8](../../README.md#coming-from-arospkg-08) and in the release notes.

## Install apkg

[Choose the archive for your CPU and ABI](../../README.md#downloads), unpack it and double-click **Install**. It copies `apkg` to `C:` and PkgManager to `SYS:Tools/PackageManager`, and sets up `SYS:Packages`. The [front page](../../README.md#install) has the steps. To update an apkg you have, see [Updating apkg itself](#updating-apkg-itself).

Click **Install** at the end of a row in PkgManager to install a program. The [PkgManager section](#pkgmanager) describes the window.

### Applications from arospkg 0.8

Before apkg 1.1 can change applications that arospkg 0.8 installed, it has to import them. No application is moved or downloaded again. Until then arospkg 0.8 keeps managing them: you can list, search and verify them, run `apkg update` and preview a change with `--dry-run`, but not install, update or remove anything.

- **In a Shell**, the first command that changes something asks `Import now?
  [y/N]`. If you answer no, the command ends with exit code 5, and later
  commands refuse without asking again.
- **In PkgManager**, a requester offers **Import** and **Not now** at the start.
  After **Not now** it asks again when you choose a change.
- **At any time**, import them with `apkg import`, or with **Settings > Set up
  AROS Packages...** in PkgManager.

If an import is interrupted, `apkg import` or the next command that changes something finishes it.

**In scripts**, put `apkg import` before the first command that changes something:

```text
apkg import
apkg install --yes zunecalc
```

apkg does not ask in a script, when its input or output is redirected, or with `--json`: a command that would change something ends with exit code 5 until the applications are imported. `--yes` does not agree to the import. `apkg import` does not ask and can be repeated; when there is nothing to import, it says so and returns 0. It cannot be previewed: `apkg import --dry-run` is refused with exit code 5.

## Find and install a program

```text
apkg search calculator
apkg show zunecalc
apkg install zunecalc
```

`show` tells you what the program needs. To install it, the software source must be reachable, even if apkg still has the archive from an earlier download. After an install, apkg prints where the program is, the command that opens its drawer, and any notes its author left:

```text
Installed zunecalc 1.0
  Location: SYS:Packages/zunecalc
  Open folder: apkg open zunecalc
```

`apkg open zunecalc` opens that drawer in Wanderer. In PkgManager, select the package and press **Open folder** under the list. With `--root`, the printed command includes the same root.

### Choose the drawer

Programs go to `SYS:Packages`. To put one elsewhere:

```text
apkg install wordcraft --to Work:Text
apkg install wordcraft --to Work:Text --remember
apkg place --category office Work:Office
apkg place --default Work:Programs
apkg place
```

`--to` applies to one installation; with `--remember` it also sets the rule for that program. `apkg place` sets the location for a program (`apkg place wordcraft Work:Text`), a category or everything else, and without arguments it lists the locations in use and the rules. `--to` takes precedence, then the rule for the program, its category and the default. `--forget` removes a rule.

Rules apply to new installations only. Installed programs are not moved, not even by an upgrade. `list`, `verify`, `run`, `upgrade`, `rollback` and `remove` find a program by name in any of these locations. If the volume with a program is not available, apkg says so. See `apkg place --help` for all forms.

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
Continue? [y/N]
```

- Required packages are installed first, from the same catalogue, and
  recorded as dependencies. If you later install one by name, it is recorded
  as installed by you.
- A replaced package is removed afterwards, as by `apkg remove`: files you
  changed or added are kept.
- A conflict stops the installation. apkg names the package to remove first
  and removes nothing itself.
- Recommended packages are listed but not installed.

Scripts need `--yes` for such a plan; without it apkg exits with 5. `apkg --dry-run install` shows the plan and the files; `--json` gives the plan as one object (`ok`, `refusal`, `steps` with `action`, `id`, `version`, `note`, and after a run `done`, `result`, `error`). Each step is a separate transaction: if one fails, the completed steps are kept and apkg lists them. A replacement is recorded before it starts. If it is interrupted after the new package is installed, the next apkg command that changes that root removes the old one and reports it.

`apkg remove` refuses to remove a package that another installed package needs, and names it. Dependencies are not removed automatically when the package that needed them is removed.

apkg does not install system libraries, commands or fonts that a program requires; `show` lists and checks them. It does not upgrade a dependency that is too old, but names the `apkg upgrade` command to run. A replacement package does not satisfy the dependencies of other packages on the old one.

### Testing and Experimental releases

Authors can mark a release as *Testing* (a candidate for the next stable release, for users who report problems) or *Experimental* (may not work at all). A release without a mark is *Stable*. `search` and `show` display the type, and apkg installs Stable releases unless you ask for another:

```text
apkg search --maturity experimental
apkg show owb
apkg install --experimental owb
apkg install --testing owb
```

`--testing` accepts Testing and Stable releases, `--experimental` accepts all three; the newest one is installed. If a program has only an Experimental release, `apkg install owb` installs nothing and prints the command that does.

Updates depend on the installed release. A Stable program is updated only to Stable releases, a Testing one to Testing or Stable, and an Experimental one to any newer release. Once a Stable release has been installed this way, only Stable updates follow. To move an installed program to a Testing or Experimental release, use `apkg upgrade --testing owb` or `--experimental`; `apkg rollback owb` restores the previous version. To return to Stable without waiting for a newer release, remove the program and install it again.

## Programs from AROS Archives

[AROS Archives](https://archives.arosworld.org) is a public archive of AROS software uploaded by its authors. The source is disabled by default. Enable it in PkgManager under **Settings > Preferences...**, or in a Shell:

```text
apkg sources enable "AROS Archives"
apkg update
apkg search ghostscript
```

Its archives are then listed together with packages from other sources; the source is shown for each. `apkg sources disable "AROS Archives"` removes them from the list. Programs you installed from it are kept and can still be verified and removed.

These archives are not signed, so apkg cannot verify who made them, and they carry no release type. apkg states this and asks before installing one. It records the SHA-256 of each downloaded archive; this detects later changes to the files but does not identify the author.

```text
apkg show dirtree
apkg install dirtree
apkg download dirtree
apkg extract dirtree
```

- `install` extracts a ZIP or LHA archive for this system to its own drawer
  and records its files. `verify`, `rollback` and `remove` then work as for any
  other program, and files you added or changed are kept.
- `download` saves the archive in the current drawer, `extract` extracts it to
  a new drawer there; `--to` selects another location. Use them for archives
  that `install` refuses: those with files for system drawers, for another
  system, with unsupported file names, or with their own installer.
- An archive has its own installer if it contains an `Install` script, or a
  file whose name starts with `Install` and whose icon starts Installer or
  IconX. apkg does not run it. Extract the archive and follow its
  instructions.
- `run` starts the program if the archive contains only one candidate.
  Otherwise use `apkg open` and start it from its drawer.

If AROS Packages and AROS Archives both have a program of the same name, the plain name selects the one from AROS Packages, and `archives/dirtree` the archive. Installed programs are never switched to another source automatically: remove the installed one first.

Newer uploads are listed by `outdated` and in the **Updates** view. Each one is confirmed separately, because the archives are not signed: `upgrade --all` updates the signed packages first and then asks about every archive. With `--yes`, or in a script, it skips them and prints the `apkg upgrade <id>` command to use. Some archives have no comparable version; a later upload is then listed as such and is upgraded only by name.

## Start a program

```text
apkg run folio
apkg run folio Work:Docs/manual.pdf
apkg run grep -c TODO Work:notes.txt
apkg run --check grafx2
```

A package with launch information can be started by name, from the Shell or with **Run** in PkgManager. There are two kinds:

- **Workbench programs** are started as by a double-click on their icon, in
  their own drawer, with the stack size and tool types from the icon. Files
  after the name are passed as if dropped on the icon (Folio opens the PDF).
  apkg waits for the program's process to appear and then prints `Started
  folio from its icon (stack 8388608 bytes from Folio.info).`; some programs
  run only once: started again, they bring up their window and the new process
  ends. For those apkg prints that the program is already running. If no
  process appears within 20 seconds, apkg says that the start was not
  confirmed and returns 5; the program may still be loading. An error means
  that Workbench refused the request or the program's file cannot be loaded.
- **Shell programs** run in your Shell window, in the directory the package
  specifies, with the remaining words as arguments. apkg returns the program's
  return code, so `apkg run grep ...` can be used in scripts. PkgManager
  starts them in a console window.

`apkg run --check <id>` checks whether the program can be started, without starting it (return code 0: yes, 5: no, with the reason). `--json` prints the result as one JSON object.

Before starting a program, apkg checks its launch information, that the program file exists and is built for this machine, that a Workbench program has an icon, and that the required libraries are present. If a check fails, the reason is shown. Older packages and many archives from AROS Archives have no launch information; start those from their drawer (**Open folder**).

The launch information is the file `application.json` in the program's drawer. A drawer you extracted or moved yourself can therefore be started by path, without an installation record:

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

`update` refreshes the catalogue, then reports how many installed packages have updates and what is new for this system:

```text
Updated the package catalogue: 110 packages for this system
2 updates available for installed packages. See them: apkg outdated
New applications (2): ferail, zgloom (back)
New build for this system (1): grafx2
Updated in the catalogue (3): limpet 0.4.0 -> 0.4.1, folio 0.4.1 -> 0.5, xrick 050500 -> 050500-aros1
Full list: apkg recent --since-last-update
```

See [What is new](#what-is-new) for what each line counts.

If one of your sources cannot be reached, its last catalogue stays in use and the others are refreshed. If no source can be reached, `apkg update` says `no software source could be reached` and ends with exit code 10. If at least one source answered, the exit code is 0.

`outdated` lists the installed version, the available version and the state. It uses the catalogue from the last `update` and downloads nothing:

```text
Updates for installed packages
Catalogue updated 2026-10-11 10:50
  Package  Installed      Available      State
  upa      1.0-aros1      1.1-aros1      update available
  upe      1.0-aros1      1.1-aros1      update blocked
    this system does not provide what the newer version needs: foo.library
```

An *available* update can be installed now. A *blocked* one cannot be installed on this machine: the newer build is for another CPU or ABI, a required library is missing, or the catalogue has no checksum for it. An available update can still fail if it would overwrite a file you changed; `apkg --dry-run --fetch upgrade <id>` downloads the archive and checks this.

`outdated --all` lists every installed package with its state and the reason, including those without a usable comparison: newer than the catalogue, versions that cannot be ordered, no longer listed, listed only for another target, or listed more than once for this target.

`outdated --json` prints the result as one JSON object. Its fields: `catalogue` (`state` `ok`, `missing` or `unreadable`, `updated`, `stale`), the counts `installed`, `newer` (updates found), `ready` (can be installed now), `confirm` (unsigned, confirmed separately) and `blocked`, and `packages`, one object per installed package with `installed_version`, `available_version`, `state`, `newer`, `requirements` and `reason`.

Exit status of `outdated`: 0 when the check ran, with or without updates; 10 when there is no readable catalogue (run `apkg update`); 5 when it was given a package name. A catalogue older than two weeks is reported.

`upgrade` installs a newer version of a package, or a newer packaging revision of the same version, and keeps files you changed. Versions are compared as numbers (1.10 is newer than 1.9) when they consist of numbers and dots, optionally with one `-testN`, `-previewN` or `-rcN` tag and a `-rN` rebuild tag (0.9.0-test2-r2, 0.9.0-test4 and 0.9.0 come in that order); apkg refuses an older version and any version it cannot order, and says why. `rollback` returns a package to its version before the last upgrade, whatever else you installed or upgraded since; files you added or changed stay, and a second `rollback` goes forward again.

An upgrade or a rollback replaces the package's own files and keeps every file you changed or added, together with any drawer that you or the program created. An upgrade needs its software source to be reachable; a rollback works without a network.

#### Programs in use

The package drawer itself stays the same drawer. A Shell whose current directory it is, or an assign that points to it, does not prevent an upgrade or a rollback and stays valid afterwards. A program that is already running keeps using the old code until you restart it.

If a program has a file or a drawer inside the package drawer open, apkg does not change that package and says:

```text
in use; close the program that uses it and try again. If none is running, restart the system
```

apkg recognises this by the open file. Many programs keep none open while they run, and their package is then updated or removed all the same. Close a program before you update or remove it.

`remove` refuses in the same case. A Shell or an assign that uses only the package drawer does not prevent removal, but its path is no longer valid afterwards.

#### Upgrade all programs

`upgrade --all` prints the plan first: the updates it will install and those it skips, with the reason. It then upgrades the packages one at a time, as `apkg upgrade <id>` would. If one fails, for example because it is in use or a file you changed would be overwritten, that package keeps its current version and the others continue; completed upgrades are not undone. apkg stops only when you cancel or when a package's files fail their check, and prints a summary at the end. `apkg --dry-run upgrade --all` prints the dry run of each package. The exit status is 0 when every planned upgrade succeeded or there was nothing to do, and 10 when any failed or was stopped; the same applies to the dry run.

## What is new

`apkg update` compares the new catalogue with the previous one, for this system (its CPU and ABI) only:

- **new application**: the catalogue had no entry with this id at all.
  Marked *back* when the catalogue first published it before your previous
  update: it was removed and has returned;
- **new build for this system**: the catalogue listed the application,
  but not for this system; now it has a build you can install;
- **updated**: the build for this system has another version or revision.
  This is not counted as a new application.

Builds for other CPUs or ABIs are not reported. If the catalogue did not change, nothing new is reported. A failed or cancelled update leaves the catalogue and the record of the last update unchanged. If there was no previous catalogue, or it came from another address, the summary lists the five most recent additions and says why.

```text
apkg recent
apkg recent --days 14
apkg recent --since 2026-10-01 --builds
apkg recent --since-last-update
apkg recent --json --limit 0
```

`recent` lists the applications most recently added or updated for this system, newest first. Each is listed by the date it was first published (*added*) or, if its current version came later, by the date of that version (*updated*). The dates come from the catalogue; reviews and changed descriptions do not affect them. If the build for this system came later than the application itself, it is a new build and is listed only with `--builds`. Applications without a date are counted but not listed.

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

`apkg discover WORDS` searches a project index for projects similar to a name or a short description, for example to find out whether another Amiga system already has such a program. The results link to the projects' pages. They are not packages and cannot be installed with apkg.

No index is configured by default. Set its address first:

```
SetEnv SAVE APKG_DISCOVER "https://example.org/search?q={searchTerms}"
apkg discover paint program
```

`{searchTerms}` is replaced by the search words, which are sent only to that address. `--service ADDRESS` uses another index once, and `--json` prints the results for a script. In PkgManager, choose **Catalogue > Similar projects...**.

### Listed, Reviewed and runtime tests

`apkg show <id>` states which checks were made for a build:

```text
  status:       Reviewed: the catalogue's automatic checks passed for this archive (suite 1, 2026-10-14): metadata, download, archive, paths, layout, cpu. Not decidable from the files: abi
  runtime tests: AROS One 1.3 x86_64/v11, QEMU (KVM), 2026-09-29: passed (install, start, remove) -- window open after 15 s
  added:        2026-09-29
  catalogue:    https://raw.githubusercontent.com/tomaszstaniak/arospkg-index/main/index-v3.json
```

- **Listed**: the entry is published. Its download is still checked against
  its size and SHA-256 before anything is installed, as for every package.
- **Reviewed**: the catalogue's automatic checks passed for this archive and
  this entry: the metadata, the size and SHA-256 of the download, a readable
  archive, safe file names, the drawer, icon and program named by the entry,
  and the CPU of its programs. The ABI cannot be read from the files. The
  checks do not install or start the program.

apkg does not ask for extra confirmation for a package that is only listed or has no runtime tests.

### Ctrl-C, redirection and terminals

Ctrl-C stops an install or upgrade during the download or right after the archive has been verified. Once files are being changed, the operation is completed and apkg reports that Ctrl-C came too late. `upgrade --all` then stops before the next package and exits with 10. Ctrl-C during `apkg update` stops the download and keeps the previous catalogue. (On mainline AROS the TCP stack itself breaks the transfer on Ctrl-C; apkg reports that as a cancel too.)

Output redirected to a file (`apkg outdated >RAM:updates.txt`) is plain text, as is output with `--plain`. In a terminal that reports its capabilities, such as Limpet, apkg uses colour and wraps to the window width; in the standard Shell window it prints plain text. Commands that apkg prints for you to copy include your `--root`, quoted when needed.

### Updating apkg itself

`apkg self-update` updates apkg and PkgManager to the latest stable release and keeps the previous files as `.old`; `--check` only compares versions. In PkgManager, use **Project > About...** and **Update apkg**. A copy such as `C:apkg` is updated together with the installation it belongs to: apkg asks once, or takes `--drawer` or `--apkg-only`. [Updating apkg](../self-update.md) has the details.

On a system that includes apkg (a snapshot, or a distribution made with the Distribution Kit), `C:apkg` belongs to the system and self-update does not change it. Use `apkg install apkg` to install a newer version as an ordinary application; the system's apkg and PkgManager then start that version. It is updated, rolled back and removed like any other program. After updating it from PkgManager, restart PkgManager. `apkg --system <command>` runs the system's own version.

A system with apkg 1.0 (`apkg --version` shows it) does not start the newer version by itself and needs another command: see [Files that belong to the AROS system](../self-update.md#files-that-belong-to-the-aros-system).

If arospkg 0.8 replaced the `C:apkg` of such a system, `apkg self-update --repair` restores the system's file, provided that the saved copy is identical to the file the system installed. PkgManager offers the same when it starts.

## Check the installed files

```text
apkg verify folio
```

This compares every installed file with its record and reports files as installed, changed locally, missing, or not part of the package. Nothing is repaired. In PkgManager, choose **Package > Verify**; the result is on the **Details** tab of the package's page.

## Remove

```text
apkg remove zunecalc
```

Files you changed and files that apkg did not install are kept and listed. PkgManager does the same with **Remove**, on the package's page and in the Package menu.

### Downloads and history

apkg keeps the previous version of every application for `rollback`. It also keeps downloaded archives. When you install the same version again, apkg uses the saved archive and prints `Using cached archive`; the software source must still be reachable. Saved archives take up to 128 MiB; above that, the least recently used are removed first.

```text
apkg cache                show the space used and the limit
apkg cache --limit 256    set the limit to 256 MiB; 0 keeps none
apkg cache --clear        remove all saved archives
```

In PkgManager, use the **Downloads** page of **Settings > Preferences...**.

`apkg prune` removes the archives and all other stored files that are no longer needed. Neither command affects `apkg rollback`.

## PkgManager

### The window

- **Left column**: a **Search** field and, under it, a list of views:
  **All applications**, **Installed**, **Updates**, **New and updated** and
  **Last refresh**, then the categories of the catalogue. One row is chosen
  at a time: a view, or one category. When installed packages have
  updates, their number stands beside **Updates**. `Run PkgManager --updates` opens the window on that view.
- **Right**: the name of what is listed, as a heading, and beside it
  **Installed only**, which narrows the chosen view or category to what is
  installed (the installed games, for example). At the end of that line,
  **Update all...**, shown while an update can be installed, and
  **Refresh**, which fetches the catalogue. Then the packages.
  Each row has the package's icon (when it has one), its name, its summary
  (cut with "..." when the list is narrow) and, at the end, a small button
  for its main action: **Install**, **Run** for an installed package,
  **Update** when a newer version or revision can be installed, or **Details**
  when it cannot be installed; its page gives the reason.
  With more than one software source, or when some release is not Stable, a
  line above the list has filters: **Release**, **Source**, and **Archives
  for other systems**, which adds the AROS Archives entries that can be
  downloaded or extracted but not installed here. Testing and Experimental
  releases are marked after the version.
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
  are under it. Entries from AROS Archives have **Download...** and
  **Extract...** there. If a newer Testing or Experimental release exists, a
  button with its version installs it after confirmation.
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
  buttons above the list. **Similar projects...** searches the
  [project index](#similar-projects) you set.
- **Package**: **Details...**, **Install**, **Install in...**, **Update**,
  **Testing or experimental release...**, **Run**, **Roll back**, **Verify**,
  **Open folder**, **Remove**, **Download archive...** and **Extract
  archive...**, for the selected package. **Install in...** asks for the drawer
  and whether to use it once, for this program, for its category or for all
  programs. The last two are for entries from AROS Archives.
- **Settings**: **Preferences...** has the pages **Software Sources**, **System
  Updates** and **Downloads** (the space saved archives may take);
  **Install locations...** shows and changes where applications are installed;
  **System Updates...** checks for a newer system;
  **Set up AROS Packages...** adds that source, and imports the applications
  of arospkg 0.8.

### What it does

- PkgManager refreshes the catalogue at start if there is none or it is more
  than two weeks old.
- **New and updated** lists the 25 applications for this machine that
  were added to the catalogue or got a new version most recently, newest
  first; the same list as `apkg recent --builds --limit 25`. **Last refresh**
  lists what the last catalogue update brought, as
  `apkg recent --since-last-update`. In both,
  the summary starts with the kind of news in bold: *added*, *updated* or
  *new build* with the catalogue's date, *new* or *back*. After **Refresh**
  the status line says how many new applications, new builds and
  updates it found. If the catalogue has no dates, or no update is recorded,
  the status line says so.
- **Install**, **Update**, **Roll back** and **Remove** show the changes and
  ask for confirmation. **Roll back** restores the version before the last
  update. **Remove** refuses to remove a package that another one needs, and
  names it.
- **Update all...** lists the updates with the installed and the new version,
  and the ones it skips with the reason. It then installs them one at a time,
  as `apkg upgrade --all` does. If one fails, the others continue. **Cancel**
  stops before the next one, and the status line shows the result. Updates from
  AROS Archives follow, each with its own confirmation.
- The window can be used while an operation runs, and further operations can be
  queued. Queued buttons show **Waiting**; click **Waiting** to remove the
  program from the queue. Closing the window clears the queue, and **Cancel**
  stops a download.
- Without a readable catalogue, PkgManager lists the installed applications,
  and Run, Open folder, Verify, Roll back and Remove still work.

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
  among its commands; see [the ARexx page](../arexx.md).

## When a download does not match the catalogue

apkg checks the size and SHA-256 of a download before it uses it. One that fails is deleted at once and nothing is installed. To keep it for diagnosis, repeat the installation with `--keep-rejected`:

```text
apkg --keep-rejected install folio
```

apkg then prints where the file is, its size, the expected SHA-256, and the SHA-256 from two separate reads of the file. If these two differ, check the disk and its driver. The file is still not used, and the next installation downloads again.
