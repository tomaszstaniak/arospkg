/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com> */
#ifndef APKG_RELEASE_H
#define APKG_RELEASE_H

/* The release of apkg and PkgManager built from this tree: the one place
   that names it. A release raises it; nothing else does. */
#ifndef APKG_RELEASE /* a test of the update between two releases names its own */
#define APKG_RELEASE "1.1.0-dev"
#endif

/* What the sources of this build were, passed by the build as PKG_BUILD_ID:
   the git commit (git rev-parse --short HEAD) for the host Makefile and the
   mainline and Raspberry Pi scripts, a hash of the sources for
   tools/build-apkg-aros.sh. A build that passes none says "unknown". Two
   builds of the same release from different sources tell themselves apart
   by it. */
#ifndef PKG_BUILD_ID
#define PKG_BUILD_ID "unknown"
#endif
#define APKG_COMMIT PKG_BUILD_ID

#endif
