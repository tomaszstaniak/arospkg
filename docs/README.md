# arospkg documentation

Current stable release: **0.8.8**. Start with the guide for your task. Each guide names the versions it applies to.

## Using the manager (arospkg 0.8.8)

- [Install and use](guide/using.md)
- [Update apkg and PkgManager](self-update.md): from the Shell or from PkgManager
- [Update window screenshots (0.7.1)](screenshots/0.7.1/README.md)
- [Downloads and release notes](https://github.com/tomaszstaniak/arospkg/releases)

## Publishing an application

- [Authoring guide](guide/authoring.md): prepare, validate and submit a package with apkg-pack 0.2.0.
- [Publish an existing archive in AROS Packages](guide/aros-packages.md): a manifest beside a ZIP you already publish, and system packages, with the pre-release apkg-pack 0.3.0-rc1.
- [Metadata reference](guide/metadata.md): every manifest field; fields used only by apkg 0.9 are marked.
- [Archive layout and testing](guide/packaging.md): package structure, limits and runtime checks.

## apkg 0.9

apkg 0.9 is in development as the common engine of [apkg-fusion](https://github.com/pomaros/apkg-fusion), together with pkg's author. Distribution maintainers can use it now through the pre-release [AROS Distribution Kit 0.9.0-rc1](https://github.com/tomaszstaniak/aros-snapshots/releases/tag/kit-0.9.0-rc1). What is stable, what is a pre-release and what is not available yet: [apkg 0.9: where it stands](../README.md#apkg-09-where-it-stands).

## Development and integration

- [Build from source](../README.md#building)
- [ARexx interface](arexx.md)
- [Application folder format](rfc/0002-application-folder.md): implemented schema.
- [Pictures in the catalogue](rfc/0003-storefront-metadata.md): icons and screenshots of packages; implemented in the client, not yet published by the public catalogue.
- [Retired package-format draft](rfc/0001-package-format.md): links to its replacements.
