apkg @VERSION@ for @SYSTEM@
@RULE@

apkg installs, updates and removes software on AROS. PkgManager does the
same in a window. This archive holds both, for @SYSTEM@,
and sets them up with AROS Packages, the shared catalogue of AROS software.

Built from: @ENGINE@
@FOR@


Install
-------

1. Get the files onto AROS. There are two downloads with the same content:

   apkg-@VERSION@-r@REVISION@-@SUFFIX@.run   for AROS itself: one file
       that unpacks itself. Save it in
       any drawer and, in a Shell there, run it:

         apkg-@VERSION@-r@REVISION@-@SUFFIX@.run

       It checks its own checksum, then writes the drawer apkg-@VERSION@
       next to itself (add TO <drawer> to unpack somewhere else). If a
       drawer of that name exists, it stops and writes nothing. With its
       icon (the .run.info download) you can start it from Wanderer; it
       then offers to run Install.
       If the Shell says the file is not executable: Protect <file> +e

   apkg-@VERSION@-r@REVISION@-@SUFFIX@.zip   the same as a ZIP, to unpack
       on another computer and copy over, or with an unarchiver you have.

2. Connect AROS to the network. Install adds AROS Packages, which is read
   over HTTPS.
3. Double-click Install in the unpacked drawer, or in a Shell:

     CD <the unpacked drawer>
     Execute Install

4. Start PkgManager: double-click it in SYS:Tools/PackageManager, or in a
   Shell: Run SYS:Tools/PackageManager/PkgManager

PkgManager shows the catalogue of AROS Packages. You do not need to type
any addresses, keys or channel names. Install puts:

  C:apkg                          the apkg command
  SYS:Tools/PackageManager/       PkgManager, this README, Install.log,
                                  the guide (Docs) and ARexx examples
  SYS:Packages/                   the applications you install and apkg's
                                  records of them; AROS Packages is its
                                  software source

What Install does depends on the system:

  No apkg yet                     Installs C:apkg and PkgManager.
  apkg present, the system not    The same; the previous C:apkg is kept as
  managed by it (a snapshot       SYS:Tools/PackageManager/apkg-previous.
  installed with InstallAROS)
  The system managed by apkg      C:apkg belongs to the system package
  (SYS:.apkg exists, a            aros-base and is updated with the system,
  distribution or a registered    so Install does not replace it. It
  snapshot)                       installs PkgManager only if the system
                                  has none.
  arospkg 0.8 installed           Shows what moving to this apkg does and
  (SYS:Packages/db exists)        asks first (see below).

Install.log in SYS:Tools/PackageManager lists what Install did.


Using apkg in a Shell
---------------------

  apkg update            download the list of available software
  apkg search eza        find a program
  apkg install eza       install it
  apkg list              installed programs
  apkg upgrade --all     install all updates
  apkg rollback eza      return it to the version before the update
  apkg remove eza        remove a program
  apkg --help            all commands

Applications go into their own drawers in SYS:Packages. PkgManager does the
same from its window: Install, Update, Update all, Remove.

To have a program elsewhere, for example on Work:, name the drawer when you
install it, or make a rule:

  apkg install wordcraft --to Work:Text
  apkg place --category office Work:Office

In PkgManager: Package > Install in... and Settings > Install locations...

Docs/using.md is the full guide, Docs/arexx.md describes the ARexx port.


AROS Archives
-------------

apkg can also list the programs of AROS Archives
(https://archives.arosworld.org). This source is off until you enable it in
PkgManager's Settings > Preferences..., or in a Shell:

  apkg sources enable "AROS Archives"
  apkg update

Its archives are not signed, and apkg asks before it installs one. Archives
with their own installer or with files for system drawers can only be
downloaded or extracted. "apkg upgrade --all" leaves programs from this
source alone; update one by name: apkg upgrade <name>


Testing and Experimental releases
---------------------------------

An author can mark a release as Testing or Experimental. It is installed only
when you ask for it:

  apkg install <name> --experimental


Updating apkg and PkgManager
----------------------------

In a Shell: apkg self-update. In PkgManager: Project > About... > Update apkg.
Both are updated together. Or unpack the newer archive and run its Install,
as above. Your applications, their settings and the software sources are
kept.

On a system managed by apkg, C:apkg is part of the system and is updated with
it (from a newer boot ISO, or from the system's update source). To have a newer
one before that, install it like a program: apkg install apkg. The system's
apkg and PkgManager then start the newer one, until the system brings one that
is newer still.

If the self-update of arospkg 0.8 replaced a C:apkg that belongs to the
system, PkgManager offers to put it back. In a Shell:
apkg self-update --repair


Coming from arospkg 0.8
-----------------------

Install finds the applications of arospkg 0.8 in SYS:Packages and asks. If
you answer y, apkg goes on managing them where they are:

- No program, setting or icon is moved, and nothing is downloaded. Each
  program keeps its version until you update it.
- The version that arospkg 0.8 kept before its last update is still there
  for Roll back.
- PkgManager and apkg do the same without Install when they are the ones you
  start first: PkgManager shows Import, and a Shell command that changes
  something asks. "Not now" keeps arospkg 0.8 in charge.

This also works when SYS: is a FAT32 volume, as on the Raspberry Pi. If the
import is cut off by a power cut, run Install again: it goes on where it
stopped.

To go back, double-click SYS:Tools/PackageManager/Back-to-0.8. arospkg 0.8
gets its records and its C:apkg back. The programs stay as they are now, so
it first lists what you installed, updated or removed since, with what
arospkg 0.8 will make of each, and asks.


Known limitations
-----------------

- System updates do not update an apkg that the system does not manage.
  If the system is later registered with a system channel (a snapshot or a
  distribution), aros-base takes over C:apkg, and system updates bring
  their own apkg.
- On a system managed by an apkg 0.9 (a snapshot up to 2026-12-13
  registered by hand), C:apkg stays that apkg 0.9, whose commands differ
  (no --yes). Use PkgManager, or update the system.
- Applications only: this archive does not allow AROS Packages to change
  system files. AROS itself is updated from a newer boot ISO, or from a
  system update source that a distribution or AROS Snapshots sets up.
- Network access is needed for the catalogue and for downloads. Programs
  are downloaded from their authors' servers.
- AROS Packages offers each program in one version at a time.


Licences
--------

apkg and PkgManager are released under the MIT licence (Licenses/apkg,
Licenses/arospkg). They contain Mbed TLS (Apache-2.0, Licenses/mbedtls),
the Mozilla CA certificate list (MPL-2.0, Licenses/cacert), zlib
(Licenses/zlib) and zunekit's Linktext (Licenses/zunekit).

Source: https://github.com/tomaszstaniak/arospkg
