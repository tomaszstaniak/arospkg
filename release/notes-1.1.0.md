apkg 1.1.0 replaces arospkg 0.8 and apkg 1.0. It manages applications on any AROS it is built for: ABIv11 distributions, mainline x86_64 ABIv1 and the Raspberry Pi.

## Changed since arospkg 0.8.8

- **Your applications are taken over where they are.** The first change asks whether to import what arospkg 0.8 installed. No program, setting or icon is moved, and nothing is downloaded. **Not now** keeps arospkg 0.8 in charge. `apkg migrate back SYS:Packages` returns to it; it first lists what you changed since the import.
- **Signed packages.** apkg checks the signature, size and SHA-256 of what it downloads before it changes a file.
- **Several software sources.** AROS Packages is set up for you. **Settings > Preferences...** adds others.
- **Install where you want.** `apkg install wordcraft --to Work:Text` for one time, `apkg place` for a rule by program, by category or for everything. In PkgManager: **Package > Install in...**
- **Update all goes on after a failure.** One application that cannot be updated no longer stops the rest. At the end apkg says what was updated and what was not.
- **File names beyond ASCII** are kept as they are, in UTF-8 and in the older Amiga encodings. When a volume cannot hold a name, apkg names it and stops before it changes anything.
- The commands, their JSON output, the exit codes and the ARexx port are those of arospkg 0.8.8. `INSTALL name TO drawer` is new in ARexx.

## Changed since apkg 1.0

- The short commands are back: `apkg install eza` instead of `apkg source-install SYS:Packages eza`. The long ones still work.
- **Roll back** returns one application to its previous version, whatever else was installed or updated since.
- The list in PkgManager shows names and descriptions, has **Run** in the row, and says why an action is not available.
- `apkg prune SYS:Packages` removes old history and keeps one way back for each application.
- On a system that brought apkg, `apkg install apkg` gives you a newer one before the next system update.

## Updating

- **From arospkg 0.8.x:** close PkgManager and run `apkg self-update`, or use **About > Check for a newer version > Update arospkg**.
- **From apkg 1.0:** unpack the archive for your system and run **Install** once. After that, `apkg self-update` and **About... > Update apkg** do it.
- **New:** unpack the archive for your system and double-click **Install**.

Checksums are in `SHA256SUMS`.

## Known limitations

- System updates come from a newer boot ISO. A running system is not updated in place.
- A FAT volume keeps no protection bits or comments, so apkg does not report changes to them there.
- An application on a volume that is not available can be listed, but not updated or removed until the volume is back.
