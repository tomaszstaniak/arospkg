apkg @VERSION@ for @SYSTEM@
@RULE@

apkg installs, updates and removes software on AROS from the Shell.
PkgManager does the same in a window. This archive contains both, for
@SYSTEM@. Install also adds AROS Packages, the
shared catalogue of AROS software.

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

Install creates or updates:

  C:apkg                          the apkg command
  SYS:Tools/PackageManager/       PkgManager, this README, Install.log,
                                  the guide (Docs) and ARexx examples
  SYS:Packages/                   installed applications and their records;
                                  AROS Packages is its software source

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
  arospkg 0.8 installed           Asks whether to import its applications
  (SYS:Packages/db exists)        (see below).

Install.log in SYS:Tools/PackageManager lists what Install did.


Using apkg in a Shell
---------------------

  apkg update            refresh the package catalogue
  apkg search eza        find a program
  apkg install eza       install it
  apkg list              installed programs
  apkg upgrade --all     install all updates
  apkg rollback eza      restore the previous version
  apkg remove eza        remove a program
  apkg --help            all commands

Close a program before you update or remove it. If one of its files is open,
apkg refuses: close the program and try again.

Each application is installed in its own drawer in SYS:Packages. To use
another location, give the drawer when installing, or set a rule for a program
or a category:

  apkg install wordcraft --to Work:Text
  apkg place --category office Work:Office

In PkgManager: Package > Install in... and Settings > Install locations...

Docs/using.md is the full guide, Docs/arexx.md describes the ARexx port.


AROS Archives
-------------

apkg can also list the programs of AROS Archives
(https://archives.arosworld.org). This source is off until you enable it in
PkgManager with Settings > Preferences..., or in a Shell:

  apkg sources enable "AROS Archives"
  apkg update

Its archives are not signed, so apkg cannot verify their authors and asks
before installing one. Archives with their own installer or with files for
system drawers are not installed; use "apkg extract" and follow their
instructions. Updates are listed with
all others; "apkg upgrade --all" asks about each unsigned one separately.


Testing and Experimental releases
---------------------------------

Authors can mark a release as Testing or Experimental. Such a release is
installed only on request:

  apkg install <name> --experimental


Updating apkg and PkgManager
----------------------------

In a Shell: apkg self-update. In PkgManager: Project > About... > Update apkg.
Both are updated together. Or unpack the newer archive and run its Install,
as above. Your applications, their settings and the software sources are
kept.

On a system managed by apkg, C:apkg is part of the system and is updated with
it (from a newer boot ISO, or from the system's update source). To use a newer
version before that, install it as an application: apkg install apkg. The
system's apkg and PkgManager then start whichever version is newer.
If the system's own version is apkg 1.0, type instead
  apkg source-install SYS:Packages apkg --yes
and use PkgManager and apkg from SYS:Packages/apkg/apkg-@VERSION@. Once apkg 1.1 has
changed something in SYS:Packages, apkg 1.0 can no longer read that drawer.

If the self-update of arospkg 0.8 replaced a C:apkg that belongs to the
system, PkgManager offers to restore it. In a Shell:
apkg self-update --repair


Coming from arospkg 0.8
-----------------------

Install asks whether to import the applications that arospkg 0.8 installed in
SYS:Packages:

- They stay in their drawers with their settings and icons, and none is
  downloaded again.
- The previous versions saved by arospkg 0.8 remain available for rollback.
- If you answer no, Install stops and arospkg 0.8 stays installed. To import
  them later, run Install again.

If apkg 1.1 was installed by the self-update of arospkg 0.8 instead,
PkgManager and the first Shell command that changes something ask. You can
also type: apkg import

Until the import, arospkg 0.8 keeps managing the applications. You can list
and search them, but not change them.

In a script, add "apkg import" before the first command that changes
something. Without it, such a command ends with return code 5, also with
--yes. "apkg import" can be repeated; when there is nothing to import, it
returns 0.

This also works when SYS: is a FAT32 volume, as on the Raspberry Pi. If the
import is interrupted, for example by a power cut, run Install again, or type
apkg import, to finish it.

To go back, double-click SYS:Tools/PackageManager/Back-to-0.8. arospkg 0.8
gets its records and its C:apkg back. Programs installed, updated or removed
after the import are not reverted; Back-to-0.8 lists them and asks first.

Back-to-0.8 comes with Install. If the self-update of arospkg 0.8 installed
apkg 1.1 instead, follow "Going back" in
https://github.com/tomaszstaniak/arospkg/blob/main/docs/self-update.md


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
- Installing and upgrading need a network connection, even if apkg still has
  the archive from an earlier download. Programs are downloaded from their
  authors' servers. Rollback and removal work without a network.
- AROS Packages offers each program in one version at a time.


Licences
--------

apkg and PkgManager are released under the MIT licence (Licenses/apkg.txt,
Licenses/arospkg). They contain Mbed TLS (Apache-2.0, Licenses/mbedtls),
the Mozilla CA certificate list (MPL-2.0, Licenses/cacert), zlib
(Licenses/zlib) and zunekit's Linktext (Licenses/zunekit).

Source: https://github.com/tomaszstaniak/arospkg
