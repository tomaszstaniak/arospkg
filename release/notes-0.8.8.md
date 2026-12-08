arospkg 0.8.8 makes the list of recent packages show new versions, not only new packages.

## Changed

- **New and updated** replaces **Recently added** in PkgManager. It lists applications by the day they were added to the catalogue or got a new version, whichever is later, and marks each row *added* or *updated*. Until now the list showed only the day an application first appeared, so an application that had been in the catalogue for months looked old even when a new version came out last week.
- `apkg recent` lists the same. `apkg recent --added` lists only new applications, as before.
- Details in PkgManager and `apkg show` give the day the current version was published beside the day the application was added.

The catalogue now carries the date of each version. Choose **Update index** (or run `apkg update`) once after updating arospkg.

## Updating

From 0.7.x or 0.8.x, close PkgManager and run `apkg self-update`, or use **About > Check for a newer version > Update arospkg**. From 0.4.x to 0.6.0, [follow the two-step update instructions](https://github.com/tomaszstaniak/arospkg/blob/main/docs/self-update.md).

Choose the archive for your system. Mainline x86_64 and Raspberry Pi builds remain experimental and need a nightly build of 2026-11-24 or later. Checksums are in `SHA256SUMS`.
