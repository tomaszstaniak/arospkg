apkg @VERSION@ for AROS x86_64 ABIv1
====================================

apkg installs, updates and removes software on AROS. PkgManager is its
window. This archive holds both, for AROS x86_64 ABIv1 (mainline AROS on a
PC), and sets them up with AROS Packages, the shared catalogue of AROS
software. This is a release candidate.

Engine: @ENGINE@
Built for: AROS x86_64 ABIv1, mainline nightly from 2026-11-24 or later.
Not for: ABIv11 distributions (AROS One and others), Raspberry Pi, i386.


Install
-------

1. Get the files onto AROS. There are two downloads with the same content:

   apkg-@VERSION@-r@REVISION@-aros-x86_64-abiv1-pc.run   for AROS itself: one file
       that unpacks itself (mainline AROS has no ZIP unpacker). Save it in
       any drawer and, in a Shell there, run it:

         apkg-@VERSION@-r@REVISION@-aros-x86_64-abiv1-pc.run

       It checks its own checksum, then writes the drawer apkg-@VERSION@
       beside itself (or into another drawer: add TO <drawer>). It never
       writes over a drawer of that name. With its icon (the .run.info
       download) it can be started from Wanderer and offers to run Install.
       If the Shell says it is not executable: Protect <file> +e

   apkg-@VERSION@-r@REVISION@-aros-x86_64-abiv1-pc.zip   the same as a ZIP, to unpack
       on another computer and copy over, or with an unarchiver you have.

2. Connect AROS to the network. Install adds AROS Packages, which it reads
   over HTTPS.
3. Double-click Install in the unpacked drawer, or in a Shell:

     CD <the unpacked drawer>
     Execute Install

4. Start PkgManager: double-click it in SYS:Tools/PackageManager, or in a
   Shell: Run SYS:Tools/PackageManager/PkgManager

PkgManager shows the catalogue of AROS Packages. Nothing has to be typed:
no addresses, keys or channel names. Install puts:

  C:apkg                          the apkg command
  SYS:Tools/PackageManager/       PkgManager, this README, Install.log
  SYS:Packages/                   the applications you install, with apkg's
                                  records; AROS Packages is its software
                                  source

What Install does depends on the system:

  No apkg yet                     installs C:apkg and PkgManager.
  apkg 0.9, the system not        the same; the previous C:apkg is kept as
  managed by it (a snapshot       SYS:Tools/PackageManager/apkg-previous.
  installed with InstallAROS)
  The system managed by apkg 0.9  C:apkg belongs to the system package
  (SYS:.apkg exists, a            aros-base and is updated with the system:
  distribution or a registered    Install leaves it. It installs PkgManager
  snapshot)                       only if the system has none.
  arospkg 0.8 installed           nothing is changed (see below).
  (SYS:Packages/db exists)

Install.log in SYS:Tools/PackageManager says what was done.


Using apkg in a Shell
---------------------

  apkg source-list SYS:Packages          the software sources
  apkg source-install SYS:Packages eza   install a program
  apkg list SYS:Packages                 what is installed
  apkg verify SYS:Packages eza           check its files

Applications go into their own drawers in SYS:Packages. PkgManager does the
same from its window: Install, Upgrade, Update all, Remove.


Updating apkg and PkgManager
----------------------------

Unpack the newer archive and run its Install, as above. Your applications,
their settings and the software sources stay as they are.

On a system managed by apkg 0.9, apkg comes with the system: it is updated
with the system (from a newer boot ISO, or from the system's update
source), not with this archive.


arospkg 0.8
-----------

apkg 0.9 does not take over an installation of arospkg 0.8 (apkg 0.8.8 and
its PkgManager) in this release. Install changes nothing on such a system;
keep using arospkg 0.8.8. Do not use both on the same SYS:Packages.


Known limitations
-----------------

- Release candidate: the commands and the window may still change before
  0.9.0.
- An apkg 0.9 that the system itself does not manage is not updated by
  system updates. If the system is later registered with a system channel
  (a snapshot or a distribution), aros-base takes over C:apkg, and system
  updates bring their own apkg.
- On a system managed by an earlier apkg 0.9 (a snapshot up to 2026-12-13
  registered by hand), C:apkg stays that earlier apkg, whose commands
  differ (no --yes). Use PkgManager, or update the system.
- Applications only: this archive gives AROS Packages no right to change
  system files. Updating AROS itself is done from a newer boot ISO, or from
  a system update source that a distribution or AROS Snapshots sets up.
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
