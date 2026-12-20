Use apkg-pack to check a ZIP or LHA archive and submit its manifest to AROS Packages, or to build a repository of your own. You can keep hosting the archive on your website, Aminet, AROS Archives or GitHub Releases.

Download [apkg-pack-0.3.0.pyz](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.3.0/apkg-pack-0.3.0.pyz) and choose a template, or let `init` write the manifest from your archive.

- [example-app.toml](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.3.0/example-app.toml) for an application in its own drawer.
- [example-system.toml](https://github.com/tomaszstaniak/arospkg/releases/download/apkg-pack-v0.3.0/example-system.toml) for commands, libraries or preferences installed under `SYS:`. System packages are installed by apkg 1.0.

## Changes since 0.3.0-rc2

- Messages name apkg 1.0, the version that installs what AROS Packages publishes.
- `check` on a file that cannot be read says so in one line instead of stopping with a Python error.

Requires Python 3.11 or later. Check the download with SHA256SUMS. See the [author guide](https://github.com/tomaszstaniak/arospkg/blob/main/docs/guide/aros-packages.md) for instructions.
