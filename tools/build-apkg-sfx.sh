#!/bin/sh
# Builds the self-extracting program of the apkg archive
# (release/apkg/sfx/apkg-sfx.c) for the system of the given compiler and SDK,
# with the ZIP reader and SHA-256 of the engine's source tree.
#
#   build-apkg-sfx.sh <engine-source> <aros-gcc> <sdk> <output>
#
# <engine-source> holds src/pkg_sha256.c, include/ and
# components/arospkg/src/libpkg/{arc,zip,lha}.c (apkg-fusion, or engine/ of
# this repository); <sdk> is the Developer drawer of a nightly or snapshot.
set -eu
e=$1; gcc=$2; sdk=$3; out=$4
here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
lib=$e/components/arospkg/src/libpkg
"$gcc" --sysroot="$sdk" -O2 -std=gnu11 -Wall -Werror=implicit-function-declaration \
  -Werror=int-conversion -Werror=incompatible-pointer-types \
  -I"$e/include" -I"$lib" -I"$e/src/apkg" \
  "$here/release/apkg/sfx/apkg-sfx.c" "$e/src/pkg_sha256.c" "$lib/arc.c" "$lib/zip.c" "$lib/lha.c" \
  "$e/src/apkg/unpack_posix.c" "$sdk/lib/libz.static.a" -o "$out"
"${gcc%gcc}objcopy" --strip-debug "$out"
ls -l "$out"
