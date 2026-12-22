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
  SYS:Tools/PackageManager/       PkgManager, this README, Install.log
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
  apkg remove eza        remove a program

Applications go into their own drawers in SYS:Packages. PkgManager does the
same from its window: Install, Update, Update all, Remove.


Updating apkg and PkgManager
----------------------------

Unpack the newer archive and run its Install, as above. Your applications,
their settings and the software sources are kept.

On a system managed by apkg, apkg is part of the system. It is updated
with the system (from a newer boot ISO, or from the system's update
source), not with this archive.


Coming from arospkg 0.8
-----------------------

Install finds SYS:Packages of arospkg 0.8, lists what will happen to each
program, and asks. If you answer y:

- Programs that AROS Packages offers are downloaded again and installed
  from their signed archives, in the current version. The others are copied
  as they are and get no updates.
- Your own files, changed settings and changed icons move into the new
  drawers. Where a newer version has its own file of that name, yours is
  beside it with the ending .from-0.8.
- The old drawer stays complete as SYS:Packages.old. Delete it when you are
  satisfied; until then you need room for both.
- Many programs are one drawer deeper than before: SYS:Packages/igame/iGame
  is now SYS:Packages/igame/iGame/iGame. Install lists the lines in S:,
  ENVARC: and SYS:WBStartup that name an old place. It does not change
  them; correct them yourself.

This also works when SYS: is a FAT32 volume, as on the Raspberry Pi. FAT
keeps no protection bits and no file comments; apkg does not report them as
changed there.

Quit PkgManager and the programs in SYS:Packages before you answer. If the
move is cut off, by a lost connection or a power cut, run Install again: it
goes on where it stopped.

To go back, double-click SYS:Tools/PackageManager/Back-to-0.8. It puts the
old SYS:Packages and the old C:apkg back, and keeps the new drawer as
SYS:Packages.undone.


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
