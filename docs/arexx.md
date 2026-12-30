# Controlling PkgManager from ARexx

While PkgManager is running, ARexx scripts can query its catalogue and start operations through the port `PKGMANAGER`.

## What you can do with it

- Check whether a program is installed, and in which version.
- Show a program's details in the PkgManager window.
- Install or remove a program. The command returns a job number, and the
  script uses it to query progress and the result, or to cancel the job.
- Request an upgrade or a rollback. PkgManager shows the plan and the user
  confirms it in the window; a script cannot confirm it. The same applies to an
  install or a removal that also changes other packages.

Scripts are subject to the same checks as the window: one operation at a time, ABI and system requirements, the root lock, conflicts with changed files and recovery of interrupted operations.

## The examples

`examples/arexx/` has five ready-to-run scripts:

| script | what it does | needs someone at the window? |
|---|---|---|
| `IsInstalled.rexx <package>` | prints whether the package is installed and which version; returns 0 if installed, 5 if not, 10 on error | no |
| `ShowPackage.rexx <package>` | brings PkgManager to the front with the package selected | no |
| `Install.rexx <package>` | installs, waits for the result and returns 0 only when installed | only when it brings other packages along |
| `InstallWatch.rexx <package> [seconds]` | installs, prints progress every second, and after `seconds` asks for a cancel if the job still allows it | only when it brings other packages along |
| `Upgrade.rexx <package>` | asks for an upgrade and waits while the user confirms or cancels it in the window | **yes** |

```
1> rx IsInstalled.rexx soliton
soliton is installed, version 2.2
1> rx Install.rexx cls
job 3: installing cls
cls is installed
```

When a script ends with a return code other than 0, `rx` adds a line such as `Error executing script 5/0`. This is only the return code, which a Shell script can test with `If WARN`.

Each example has its own `ask` procedure of six lines, which you can copy into your own scripts. [Results and errors](#results-and-errors) explains how it works.

## The port

- **Name:** `PKGMANAGER`, in capitals: `ADDRESS PKGMANAGER` works as
  written, `ADDRESS 'pkgmanager'` does not. It exists only while PkgManager
  runs.
  PkgManager does not start itself, and nothing runs in the background when
  it is closed. `SHOW('P', 'PKGMANAGER')` tells a script whether it is there.
- **A second PkgManager** keeps its window but has no port. Its title says
  "PkgManager (no ARexx port)", so scripts always reach the first one. When
  the first quits, the name is free again for the next PkgManager started.
- **Without ARexx**, for example when `rexxsyslib.library` cannot be opened,
  PkgManager works normally and shows the same title. The window and `apkg` do
  not need ARexx.
- **Which interface:** `VERSION` answers
  `PkgManager 1.1.0 ARexx 2 sha256 <hash of the running binary>`. The fourth
  word is the interface version. It changes only when an existing command
  changes meaning; new commands and new fields can appear without changing
  it, and `HELP` lists the commands there are. A script written for
  interface 1 (arospkg 0.8) works with interface 2: the only difference is
  that an install which changes more than its package waits for the user.

## Commands

Names are not case-sensitive and must be written in full. Arguments follow AmigaDOS rules: `"double quotes"` hold spaces, `*"` is a quote inside them, and keywords can be written `FIELD state` or `FIELD=state`.

| command | arguments | result on success | typical errors |
|---|---|---|---|
| `VERSION` | | `PkgManager 1.1.0 ARexx 2 sha256 <hex>` | |
| `HELP` | | every command name, space separated | |
| `LIST` | `[INSTALLED] [MATCH <text>] [SOURCE <name>] [MATURITY <level>]` | package ids, space separated; empty when none. `MATURITY` is `stable`, `testing`, `experimental` or `unknown` | `NOINDEX`, `BADARGS` |
| `SOURCES` | | the software sources, one line each: `on` or `off`, `signed` or `unsigned`, then the name | |
| `SOURCE` | `<name> ON\|OFF` | `on` or `off`: the new state of the source | `NOTFOUND`, `BADARGS`, `BUSY` |
| `DOWNLOAD` | `<package> TO <drawer>` | job number; saves an archive of AROS Archives | `NOTFOUND`, `BUSY`, `CLOSING`, `NOTALLOWED` (not an archive of AROS Archives) |
| `EXTRACT` | `<package> TO <drawer>` | job number; extracts an archive of AROS Archives to a new drawer | `NOTFOUND`, `BUSY`, `CLOSING`, `NOTALLOWED` (as above) |
| `INFO` | `<package> [FIELD <name>]` | one `name value` line per field, or only the value of `FIELD` | `NOTFOUND`, `BADARGS` (unknown field) |
| `REQUIREMENTS` | `<package>` | one line per requirement, probed now: `crt.library: satisfied (already open, version 5)`; empty when none | `NOTFOUND` |
| `SHOW` | `<package>` | empty; the window comes to the front with the package selected | `NOTFOUND` |
| `UPDATE` | | job number | `BUSY`, `CLOSING` |
| `INSTALL` | `<package> [TO <drawer>]` | job number; without `TO` it goes to `SYS:Packages`, or where the user chose to install such programs; the user confirms the plan in the window when it changes other packages too, and always for an archive of AROS Archives and for a Testing or Experimental release | `NOTFOUND`, `BUSY`, `CLOSING`; the job fails with `EXISTS` when it is installed already, or is the package `apkg` and not newer than the running one |
| `REMOVE` | `<package>` | job number; the user confirms the plan in the window when it changes other packages too | `NOTFOUND`, `BUSY`, `CLOSING`; the job fails with `REQUIRED` when another package needs it |
| `UPGRADE` | `<package>` | job number; the user confirms the plan in the window | `NOTFOUND`, `BUSY`, `CLOSING` |
| `ROLLBACK` | `<package>` | job number; the user confirms the plan in the window | `NOTFOUND`, `BUSY`, `CLOSING` |
| `UPGRADEALL` | | job number (`op` is `upgrade-all`); the user confirms the list in the window. Unsigned updates from AROS Archives are not included; `message` names them, and `UPGRADE <package>` starts one. The job is `done` when every package was upgraded or there was nothing to upgrade, `failed` when any failed (`error` is the first failure's), `cancelled` when it was stopped; `message` has the counts | `BUSY`, `CLOSING` |
| `JOB` | `[<job>] [FIELD <name>]` | the job's fields (below); the latest job when no number is given | `NOJOB` |
| `WAIT` | `[<job>] [FIELD <name>]` | the same, but only once the job has ended | `NOJOB`, `BUSY` (too many scripts are waiting) |
| `CANCEL` | `[<job>]` | `requested`, or `declined` for a job waiting for confirmation | `NOTCANCELLABLE`, `FINISHED`, `NOJOB` |
| `QUIT` | | `closing`; the same as the close gadget | |
| `LASTERROR` | | why this script's last command failed: `CODE text`; empty after a success. Ask right after the failure | |
| `RUN` | `<package>` | job number; the job's `message` says what was started, that the program is already running, or that Workbench accepted the request and the start was not confirmed; the job is `done` in all three cases. Starting needs the package's description (see [Start a program](guide/using.md#start-a-program)); a Shell program gets a console window of its own | `NOTFOUND`, `BUSY`, `CLOSING`; the job fails with `CANNOTRUN`, `REQUIRES` or `CONFLICT` (another CPU or ABI) |
| `VERIFY` | `<package>` | job number; the job's `message` gives the counts (as installed, changed locally, missing, not the package's) | `NOTFOUND`, `BUSY`, `CLOSING` |
| `OUTDATED` | `[SHOW] [FIELD <name>]` | the updates of installed packages, one `name value` line each: `catalogue` (`ok`, `missing`, `unreadable`), `updated`, `stale`, `installed`, `newer`, `ready`, `blocked`, and `packages` with the ids that have something newer, updates from AROS Archives included. `SHOW` also brings the window forward on the Updates list. `FIELD count` answers only the number of updates the window lists, `FIELD names` only their ids | |

One operation runs at a time. The window has a queue, but scripts cannot add to it: a command that starts a job answers `BUSY` while another operation runs. `WAIT` for the job and send the command again.

`INFO` fields: `id version revision state installedversion installedrevision summary category arch abi kind size requires canupgrade canrollback compatibility requirements`. `compatibility` is `native`, `incompatible` or `undetermined`: whether the package's declared CPU and ABI match this machine. It is based on the catalogue entry only. `requirements` is the result of checking the package's requirements on this machine: `satisfied`, `missing`, `undetermined`, `none` (it states none), or `not checked` (the package is not compatible). `apkg show` prints the same results. `INFO` describes a package built for another target too; `LIST` leaves such packages out. `state` is `installed` or `available`. `requires` lists the machine requirements as the catalogue names them. `canupgrade` and `canrollback` are `1` or `0`, the same as for the window's buttons.

After these `INFO` has fields that come with several software sources: `name` (the id again), `source` (which source offers it), `publisher` (its key), `offer` (what the sources offer compared with what is installed: `install`, `upgrade`, `current`, `older`, `other-authority`, `conflict`, `unavailable`, `system` or, since 1.1.1, `included`: the package `apkg` when the running PkgManager is that version or newer), `action` (the word on the window's button), `installed` (`yes` or `no`) and `location` (the drawer that holds the drawer of an installed package, `SYS:Packages` for most). `file` and `uploaded` are the file name and day of an archive of AROS Archives, empty for others. `maturity` is `stable`, `testing`, `experimental` or `unknown` (an archive states none), and `preview` is a newer release beyond that, as version and level (`13.0 experimental`), or empty. An archive is named `archives/<name>` when a package has its name too. `offer` is `away` for a package on a volume that is not mounted; it cannot be changed until the volume is available. For an installed package the fields of `apkg info` follow, such as `license`, `repository` and `signature`.

`OUTDATED` uses the same data as `apkg outdated` and the window's Updates list and downloads nothing. `newer` counts updates found, `ready` those that can be started now, `blocked` those this machine cannot take. `canupgrade` in `INFO` is 1 only for an update that can be started now, as for the window's **Update** button.

`LIST` reads the catalogue as PkgManager last fetched it. `LIST INSTALLED` reads the record of installed packages, including any the catalogue no longer has; with `MATCH` it searches the catalogue and keeps the installed ones. `INFO` finds a package in the catalogue first and in the record of installed packages after that. None of these commands changes anything.

## Results and errors

A command that succeeds sets `RESULT` (with `OPTIONS RESULTS`) and RC 0. A command that fails sets RC 5, 10 or 20, and `LASTERROR` then says why, as a code and a sentence:

| RC | code | meaning |
|---|---|---|
| 20 | `BADCOMMAND` | no such command |
| 20 | `BADARGS` | missing, extra or malformed argument, or an unknown field |
| 10 | `NOTFOUND` | the package is not in the catalogue (and, for `INFO`, `REMOVE`, `UPGRADE`, `ROLLBACK`, not installed either) |
| 10 | `NOINDEX` | no catalogue yet; `UPDATE` fetches it |
| 10 | `NOJOB` | no job with that number; the last 32 jobs are kept |
| 10 | `CLOSING` | the window is closing and takes no new work |
| 10 | `CANNOTSTART` | the worker process could not be started |
| 10 | `TOOLONG` | the answer would exceed 65535 bytes; narrow `LIST` with `MATCH` |
| 10 | `NOMEM` | there was no memory for the answer. A command that changes something (`UPDATE`, `INSTALL`, `REMOVE`, `UPGRADE`, `ROLLBACK`, `CANCEL`, `QUIT`) has its answer allocated before it acts, so for those `NOMEM` means nothing was done. A `WAIT` that fails this way leaves the job as it was. A job refused because its own bookkeeping cannot be allocated answers `CANNOTSTART` |
| 10 | `UNRESOLVED` | an operation was interrupted; run `apkg doctor --retry` in a Shell |
| 10 | `LOCKED` and the other status codes | the package root could not be read, as for a job below |
| 5 | `BUSY` | another operation is running or waiting for confirmation; the text names it |
| 5 | `NOTCANCELLABLE` | the job is past the point where it can be cancelled |
| 5 | `FINISHED` | the job has already ended |

**RC on current AROS distributions.** The Regina interpreter in AROS One
1.3, and in other ABIv11 distributions built before the fix in AROS contrib
`0258b5de4` (2026-09-18), puts a successful command's result text into RC and leaves RC empty after a failure. A script that tests `IF RC = 0` there misreads every answer. On all versions, `RESULT` is set after success and dropped after failure. The examples test that, and ask `LASTERROR` for the reason:

```rexx
ask: PROCEDURE EXPOSE answer error
  DROP result
  ADDRESS PKGMANAGER arg(1)
  IF symbol('RESULT') = 'VAR' THEN DO; answer = result; error = ''; RETURN 1; END
  ADDRESS PKGMANAGER 'LASTERROR'
  answer = ''; error = result
  RETURN 0
```

`LASTERROR` belongs to the script that asks. Two scripts running at once each get their own: PkgManager tells them apart by the port their commands come back to and the task that owns it. That holds for as long as the error is kept. A success from the same script clears it, and once 32 other scripts have failed after it, it is dropped to make room. So ask right after the failure. The same check has one gap: a new script asking `LASTERROR` before it has failed at all could read a finished script's leftover, if its port and task happen to land at the same addresses.

PkgManager never sets a variable in the calling script. A version that set `RC2` that way crashed RexxMast after about thirty calls made from inside a `PROCEDURE`.

## Jobs

After an update from arospkg 0.8, its applications must be [imported](guide/using.md#applications-from-arospkg-08) once before they can be changed. The ARexx port cannot import them: until it is done in the window or with `apkg import` in a Shell, a job that changes something fails with `NOTALLOWED`. `LIST`, `INFO`, `RUN`, `VERIFY` and `UPDATE` work as before.

`UPDATE`, `INSTALL`, `REMOVE`, `UPGRADE` and `ROLLBACK` start a job and answer at once with its number. The number only means that the job was accepted; use `WAIT` or `JOB` for the result. Jobs started in the window have numbers too, so a script can query them.

`JOB` and `WAIT` answer with these fields: `id op package origin state phase done total cancancel error message`.

| state | meaning |
|---|---|
| `preview` | an upgrade or rollback is working out its plan (interface 1 only) |
| `confirm` | the plan is shown in the window, waiting for the user's decision |
| `running` | the operation runs; `phase` is `download`, `verify`, `extract` or `publish`, with `done`/`total` in bytes; `total` is 0 while it is not known |
| `done` | it succeeded |
| `failed` | it did not; `error` is the code and `message` is the explanation |
| `cancelled` | a cancel was honoured and nothing was installed |
| `declined` | the plan was not confirmed; nothing changed |

`origin` is `arexx` or `window`. `error` for a failed job is one of `LOCKED UNRESOLVED STALE NOTFOUND EXISTS VERIFY CONFLICT IO NOMEM NETWORK REQUIRES REQUIRED CANNOTRUN NOTALLOWED FAILED`. `REQUIRES` is something this system or the sources do not have, `REQUIRED` a package another one needs, `STALE` a root that changed while the plan was made (ask again). An upgrade with nothing newer to install is `NOTALLOWED`.

- **One job at a time**, whoever starts it. While one runs or waits for
  confirmation, new jobs from ARexx get `BUSY`; operations chosen in the window
  are queued. A job counts as running until the window has recorded its outcome,
  so the next job never gets the previous one's result. PkgManager and an
  `apkg` in a Shell cannot change the same drawer at the same time; a job that
  finds it locked by `apkg` fails with `LOCKED`.
- **Cancelling is the installer's decision.** `CANCEL` is accepted only while the
  job's last report said it could still stop (`cancancel 1`): during the
  download and after verification, before anything is installed. Otherwise
  it answers `NOTCANCELLABLE`. `requested` means the request was passed on.
  The final state, `cancelled` or `done`, comes from the job itself: ask
  `WAIT`. A job waiting for confirmation is declined by `CANCEL`, as by the
  window's Cancel.
- **Confirmation stays in the window.** An upgrade or rollback from ARexx
  opens the same plan the button does, and waits for the answer there. So
  does an install or a removal whose plan changes more than the package
  named. A script cannot confirm it.
- **Polling.** A script may ask `JOB` in a loop without any pause: the job
  still finishes and the window keeps answering clicks. PkgManager takes a
  few commands at a time and lets its own input and the worker's messages
  in between, and the worker runs at the window's priority. `InstallWatch.rexx`
  pauses for a second between queries, which uses less CPU time.
- **The script may end** while its job runs. The job continues, and any later
  script can ask for it by number.
- **Closing the window** by the close gadget or `QUIT` is safe during a
  job. A cancellable job is cancelled, any other is finished first. The
  window then quits after the job has ended, and a `WAIT` in progress gets the
  final state before the port closes.

## Limits

- Mainline AROS (ABIv1) has no Rexx interpreter of its own. The port and its
  commands work there, for programs that send them. The example scripts were
  tested on AROS x86_64 ABIv11.
- PkgManager has to be running already. A script that needs it can start it
  with `Run >NIL: <drawer>/PkgManager`. Nothing starts it on demand.
- There is no unattended upgrade or rollback, and no way to skip a
  confirmation.
- Messages in `message` and after `LASTERROR`'s code are for people; the
  codes are what a script should compare.
- An answer is at most 65535 bytes, the limit of an ARexx string.
