apkg @VERSION@
@RULE@

Find, install, start, update and remove software for AROS, with apkg in
the Shell or PkgManager on the desktop. This archive is for
@SYSTEM@.

After an update from arospkg 0.8
--------------------------------

The applications arospkg 0.8 installed are imported: they stay in
SYS:Packages with their settings and icons, and arospkg 0.8 can no
longer manage them. PkgManager does this when it starts again after its
update. In a Shell, the first command that uses SYS:Packages does it, for
example:

  apkg list

Your own files in this drawer are kept.

A new installation
------------------

Keep this drawer where you want it and start PkgManager from its icon.
To use apkg in the Shell, copy it to C:

  Copy apkg C:
  apkg --help

Updating apkg and PkgManager
----------------------------

In PkgManager, open About and choose Update apkg. In a
Shell:

  apkg self-update

Both update the two programs together. A copy in C: is updated too, once
you have included it. If apkg and PkgManager came with your AROS system
and are managed by it, they are updated with the system, and
self-update leaves them alone.

If an update was interrupted:

  apkg self-update --recover

Files
-----

  PkgManager        the window
  apkg              the command
@EXAMPLES@  BUILD.txt         the build and the checksums of both programs
  licenses/         licences of the libraries used

Questions and problems: https://github.com/tomaszstaniak/arospkg/issues
