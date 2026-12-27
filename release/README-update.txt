apkg @VERSION@
@RULE@

Find, install, start, update and remove software for AROS, with apkg in
the Shell or PkgManager on the desktop. This archive is for
@SYSTEM@.

After an update from arospkg 0.8
--------------------------------

arospkg 0.8 keeps managing the applications it installed until you
import them into apkg 1.1. Until then you can list, search and verify
them, but not install, update or remove anything.

The import leaves the applications in SYS:Packages with their settings
and icons, and downloads none of them again. After it, arospkg 0.8 can no
longer manage them.

  PkgManager        asks when it starts. After "Not now", choose
                    Settings > Set up AROS Packages to import them.
  Shell             the first command that changes something asks. You
                    can also import them yourself:

                      apkg import

  Scripts           must run "apkg import" before the first command that
                    changes something. Without it, that command ends with
                    exit code 5, also with --yes.

Commands such as "apkg list" never import anything. Your own files in
this drawer are kept.

Going back to arospkg 0.8
-------------------------

Quit PkgManager. If you have imported the applications, first return
them. If you installed, updated or removed any since the import, the
command lists them; add --yes to go on:

  apkg migrate back SYS:Packages

Then restore the programs. If arospkg was installed as a package, in
SYS:Packages/arospkg:

  apkg rollback arospkg
  Copy SYS:Packages/arospkg/apkg C:

If you unpacked arospkg into a drawer of your own, the update kept each
file it replaced beside the new one, as <file>.old. Delete the new
file and give the old one its name back. For C:apkg:

  Delete C:apkg
  Rename C:apkg.old C:apkg

Do the same for apkg and PkgManager in that drawer. If the .old files are
gone or newer than 0.8, use the arospkg 0.8.8 archive from
https://github.com/tomaszstaniak/arospkg/releases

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
