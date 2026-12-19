# arospkg documentation

Current stable release: **1.0.0**. Start with the guide for your task. Each guide names the versions it applies to.

| I want to | Guide |
|---|---|
| install programs on my AROS | [Install apkg](../README.md#install) |
| add apkg to an AROS I build myself | [Add apkg to an existing AROS build](add-apkg-to-your-aros.md) |
| make a distribution from a snapshot | [Build a distribution](https://github.com/tomaszstaniak/aros-snapshots/blob/main/kit/README.md#quick-start) |
| ship updates of my distribution | [Publish an update](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/publish-an-update.md) |
| get my program into AROS Packages | [Publish an application](guide/aros-packages.md#quick-start) |
| run my own package repository | [Create a repository](https://github.com/tomaszstaniak/arospkg-index/blob/main/docs/create-a-repository.md) |

## Using apkg 1.0 (AROS x86_64 ABIv1)

- [Download, install, find and update programs, update the system](../README.md#install): on the front page of this repository.
- [If something fails](../README.md#if-something-fails)
- [Release notes of apkg 1.0.0](../release/notes-1.0.0.md)
- AROS Snapshots with apkg set up: [using a snapshot](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/using-a-snapshot.md)

## Using arospkg 0.8.8 (ABIv11 distributions, Raspberry Pi)

- [Install and use](guide/using.md)
- [Update apkg and PkgManager](self-update.md): from the Shell or from PkgManager
- [Update window screenshots (0.7.1)](screenshots/0.7.1/README.md)
- [Downloads and release notes](https://github.com/tomaszstaniak/arospkg/releases)

## Publishing an application

A package you submit reaches apkg 1.0 and arospkg 0.8.x from the same manifest.

- [Publish an existing archive in AROS Packages](guide/aros-packages.md): a manifest beside a ZIP or LHA you already publish, and system packages, with the pre-release apkg-pack 0.3.0-rc2.
- [Authoring guide](guide/authoring.md): prepare, validate and submit a package with apkg-pack 0.2.0.
- [Metadata reference](guide/metadata.md): every manifest field; fields used only by apkg 1.0 are marked.
- [Archive layout and testing](guide/packaging.md): package structure, limits and runtime checks.
- [Test your package before you submit it](https://github.com/tomaszstaniak/arospkg-index/blob/main/docs/test-your-package.md): your own copy of the catalogue, keys and channel.

## Distributions

The AROS Distribution Kit and the guides for distribution maintainers are in [AROS Snapshots](https://github.com/tomaszstaniak/aros-snapshots/blob/main/docs/for-distributions.md).

## Development

- [Building and versioning apkg 1.0](engine.md)
- [Build arospkg 0.8.x from source](../README.md#arospkg-08x)
- [ARexx interface](arexx.md)
- [Application folder format](rfc/0002-application-folder.md): implemented schema.
- [Pictures in the catalogue](rfc/0003-storefront-metadata.md): icons and screenshots of packages; implemented in the client, not yet published by the public catalogue.
- [Retired package-format draft](rfc/0001-package-format.md): links to its replacements.
