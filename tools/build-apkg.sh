#!/bin/sh
# Builds apkg and PkgManager from the common engine in engine/.
# One entry for every target; the recipes themselves stay in engine/tools.
#
#   tools/build-apkg.sh host        the host apkg (engine/build/apkg), for
#                                  authoring tools and the catalogue
#   tools/build-apkg.sh test        the engine's host test suites
#   tools/build-apkg.sh aros-v1     apkg and PkgManager for AROS x86_64 ABIv1
#                                  (mainline nightlies and snapshots)
#   tools/build-apkg.sh aros-v11    the same for AROS x86_64 ABIv11
#   tools/build-apkg.sh raspi       the same for the Raspberry Pi (aarch64 ABIv1)
#   tools/build-apkg.sh pomaros     apkg and PkgManager for PomAROS (aarch64)
#
# aros-v1 needs AROS_V1_TC (the directory holding x86_64-aros-gcc) and
# AROS_V1_SDK (the Developer drawer of a nightly, or the SDK of a snapshot:
# aros-pc-x86_64-<date>-<commit>-sdk.tar.xz). aros-v11 takes the same two
# variables, naming the ABIv11 GCC and an ABIv11 Developer drawer. raspi
# needs AROS_V1_SDK of a Pi nightly and AROS_CC/AROS_AR of its clang
# toolchain. pomaros needs
# APKG_AROS_SDK (a PomAROS SDK), APKG_AROS_TOOLS (the AROS LLVM cross
# toolchain: bin/clang and lib/generic) and APKG_AROS_HOST_TOOLS (a
# collect-aros built for this host); see docs/engine.md.
#
# Output: build/apkg/<target>/ (OUT overrides it). The 0.8 client is built
# as before, with src/build*.sh and tools/make-rc.sh.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
engine=$here/engine
target=${1:?"usage: $0 host|test|aros-v1|aros-v11|raspi|pomaros"}
case $target in
host)
    make -s -C "$engine" build/apkg
    "$engine/build/apkg" --version
    ;;
test)
    make -C "$engine" test-fusion
    (cd "$engine" && sh tests/apkg/sanitize.sh)
    make -C "$engine" test
    (cd "$engine" && sh components/arospkg/tests/run-host-tests.sh)
    make -C "$engine" check-symbols
    (cd "$engine" && sh tests/docs-links.sh)
    ;;
aros-v1)
    OUT=${OUT:-$here/build/apkg/x86_64-aros-v1} sh "$engine/tools/build-pkgmanager-mainline.sh"
    ;;
aros-v11)
    AROS_ABI=v11 OUT=${OUT:-$here/build/apkg/x86_64-aros-v11} sh "$engine/tools/build-pkgmanager-mainline.sh"
    ;;
raspi)
    : "${AROS_CC:?set AROS_CC to the Pi clang wrapper}" "${AROS_AR:?set AROS_AR}"
    AROS_RUNTIME=raspi OUT=${OUT:-$here/build/apkg/aarch64-aros-v1-raspi} sh "$engine/tools/build-pkgmanager-mainline.sh"
    ;;
pomaros)
    out=${OUT:-$here/build/apkg/aarch64-aros-v1-pomaros}
    APKG_AROS_GUI=1 APKG_AROS_RUNTIME=${APKG_AROS_RUNTIME:-native} APKG_AROS_OUT=$out \
        sh "$engine/tools/build-apkg-aros.sh"
    ;;
*)
    echo "$0: unknown target $target" >&2; exit 2 ;;
esac
