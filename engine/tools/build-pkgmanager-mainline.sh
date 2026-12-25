#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
#
# Cross-build the apkg command and PkgManager for mainline AROS (ABIv1):
# x86_64 with the mainline GCC toolchain, or the Raspberry Pi (aarch64)
# with its clang wrapper. Build only: no system is started or changed.
#
#   AROS_V1_TC    directory of the x86_64-aros-gcc toolchain
#   AROS_V1_SDK   the Developer drawer of a mainline nightly (or the SDK of
#                 a nightly snapshot); programs built against an SDK from
#                 2026-11-24 or later need a nightly from that day or later
#                 (struct Process changed then)
#   AROS_CC, AROS_AR  another compiler and archiver instead, for instance
#                 the Pi's aarch64-aros-clang and aarch64-aros-ar
#   AROS_OBJCOPY  the objcopy that strips debug information (default: beside
#                 the archiver)
#   AROS_ABI      v1 (default), or v11
#   AROS_RUNTIME  native (default), or raspi for the Raspberry Pi: the last part
#                 of the target whose packages the programs look for
#   OUT           output directory (default build-aros/x86_64-aros-v1)
#
# The SDK is passed as the sysroot: the compiler's built-in sysroot may be
# an older system's, and the startup code linked in must match the headers.
# Implicit function declarations are errors.
set -eu
: "${AROS_V1_SDK:?set AROS_V1_SDK to a mainline Developer SDK}"
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cc=${AROS_CC:-${AROS_V1_TC:?set AROS_V1_TC to the directory holding x86_64-aros-gcc}/x86_64-aros-gcc}
ar=${AROS_AR:-$AROS_V1_TC/x86_64-aros-ar}
sdk=$AROS_V1_SDK
out=${OUT:-$repo/build-aros/x86_64-aros-v1}
for need in "$cc" "$ar" "$sdk/lib/startup.o" "$sdk/lib/libz.static.a"; do
    [ -e "$need" ] || { echo "missing $need" >&2; exit 2; }
done
mkdir -p "$out"
cd "$repo"
sources=$(make -s print-apkg-sources)
warn="-Wall -Wextra -Werror=implicit-function-declaration -Werror=int-conversion -Werror=incompatible-pointer-types -Werror=return-type"
set -- -O2 -std=gnu11 --sysroot="$sdk" -DPKG_ABI=\"${AROS_ABI:-v1}\" -DPKG_RUNTIME=\"${AROS_RUNTIME:-native}\" -DPKG_BUILD_ID=\"$(git rev-parse --short HEAD)\" -Iinclude -Isrc/apkg

# The archive this build updates itself from (release_io.c): the CPU and ABI
# name it on a PC, the Raspberry Pi's build says so.
[ "${AROS_RUNTIME:-native}" = raspi ] && set -- "$@" -DPKG_TARGET=\"aarch64-aros-raspi\"
# A test of an update between releases builds one that calls itself another.
[ -n "${APKG_TEST_RELEASE:-}" ] && set -- "$@" -DAPKG_RELEASE=\"$APKG_TEST_RELEASE\"
sh tools/ca-bundle-c.sh third_party/cacert/cacert.pem > "$out/pkg_cabundle.c"

# Randomness: mainline AROS answers getentropy() from entropy.resource.
# ABIv11 has no getentropy(), so its build takes the jitterentropy collector
# of the inherited client (-O0 is upstream's requirement) for both the
# engine's random bytes and Mbed TLS, never a weaker fallback.
entropy=components/arospkg/src/tls/entropy_getentropy.c
jent=
if [ "${AROS_ABI:-v1}" = v11 ]; then
    je=components/arospkg/third_party/jitterentropy
    mkdir -p "$out/jent"
    for source in "$je"/src/*.c; do
        "$cc" -O0 -std=gnu99 -fwrapv -w --sysroot="$sdk" -Icomponents/arospkg/src/tls/jent-aros -I"$je" -I"$je/src" \
            -c "$source" -o "$out/jent/$(basename "$source" .c).o"
    done
    rm -f "$out/libjent.a"; "$ar" rcs "$out/libjent.a" "$out"/jent/*.o
    entropy=components/arospkg/src/tls/entropy_jent.c
    jent="-DPKG_ENTROPY_JENT -Icomponents/arospkg/src/tls/jent-aros -I$je $entropy components/arospkg/src/tls/random_drbg.c $out/libjent.a"
fi

# The inherited client's Mbed TLS (components/arospkg/third_party/mbedtls)
# for the downloads of both programs, with its configuration and entropy;
# compiled for size, once. MBEDTLS_TEST_SW_INET_PTON: posixc has no
# inet_pton.
mb=components/arospkg/third_party/mbedtls
config=components/arospkg/src/tls/mbedtls_config.h
mkdir -p "$out/mbedtls"
for source in "$mb"/library/*.c; do
    object=$out/mbedtls/$(basename "$source" .c).o
    [ "$object" -nt "$source" ] && [ "$object" -nt "$config" ] && continue
    "$cc" "$@" -Os -w -DMBEDTLS_CONFIG_FILE='<mbedtls_config.h>' -DMBEDTLS_TEST_SW_INET_PTON \
        -Icomponents/arospkg/src/tls -I"$mb/include" -I"$mb/library" -c "$source" -o "$object"
done
rm -f "$out/libmbedtls.a"; "$ar" rcs "$out/libmbedtls.a" "$out"/mbedtls/*.o
# Both TLS glues define mbedtls_hardware_poll and mbedtls_ms_time, and
# SocketBase is in the client's net.c and in src/pkg_fs_posix.c: the link
# accepts those duplicates, as tools/build-apkg-aros.sh does.
libpkg=components/arospkg/src/libpkg
both="-DAPKG_FUSION -Icomponents/arospkg/src/tls -I$mb/include"
tls="components/arospkg/src/tls/mbedtls.c components/arospkg/src/tls/platform_aros.c src/pkg_tls_aros.c $out/pkg_cabundle.c ${jent:-$entropy} $out/libmbedtls.a $sdk/lib/libz.static.a -L$sdk/lib -lpthread"
compile() {
    name=$1; shift
    "$@" -o "$out/$name" 2> "$out/$name.log" || { cat "$out/$name.log" >&2; return 1; }
    cat "$out/$name.log" >&2
}
# The command, with the update of itself and PkgManager from a release
# (components/arospkg/src/pkg/selfupdate.c), as PkgManager has it.
# shellcheck disable=SC2086
compile apkg "$cc" "$@" $warn -Wl,--allow-multiple-definition $both -DMBEDTLS_CONFIG_FILE='<mbedtls_config.h>' \
    -DAPKG_UNPACK -DAPKG_RELEASE_UPDATE -Icomponents/arospkg/src/pkg src/apkg/main.c src/apkg/classic.c src/apkg/view.c src/apkg/everyday.c components/arospkg/src/pkgmanager/pm_plan.c $sources src/apkg/unpack.c $libpkg/*.c \
    components/arospkg/src/pkg/selfupdate.c components/arospkg/src/pkg/present.c components/arospkg/src/pkg/hint.c components/arospkg/third_party/aros-xterm/aros_tty_client.c \
    $tls & apkg_job=$!
# shellcheck disable=SC2086
compile PkgManager "$cc" "$@" $warn -Wl,--allow-multiple-definition $both -DMBEDTLS_CONFIG_FILE='<mbedtls_config.h>' \
    -DLINKTEXT_EMBEDDED -Icomponents/arospkg/third_party/zunekit \
    $libpkg/*.c components/arospkg/src/pkgmanager/*.c components/arospkg/third_party/zunekit/*.c src/apkg/unpack.c src/apkg/everyday.c src/apkg/view.c $sources \
    $tls & manager_job=$!
wait "$apkg_job"
wait "$manager_job"
# Without debug information: it names the build machine's directories (the
# toolchain's own libgcc has them too), which do not belong in a system.
objcopy=${AROS_OBJCOPY:-${ar%ar}objcopy}
"$objcopy" --strip-debug "$out/apkg"
"$objcopy" --strip-debug "$out/PkgManager"
ls -l "$out/apkg" "$out/PkgManager"
