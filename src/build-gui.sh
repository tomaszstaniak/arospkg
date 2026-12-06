#!/bin/sh
# Build PkgManager, the Zune front end, for ABIv11 -- AROS One x86_64.
# Same toolchain, SDK and libraries as build.sh; libpkg is compiled in, so the
# window and the Shell client are the same code with a different front.
set -e
TC=${TC:-$HOME/Work/AROS/toolchain}
SDK=${SDK:-$HOME/Work/AROS/sdk}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-$HERE/../PkgManager}

CC="$TC/x86_64-aros-gcc"; AR="$TC/x86_64-aros-ar"; TAG=abiv11-x86_64
. "$HERE/tls/tls.sh"
BUILD_ID=$(cat "$HERE"/libpkg/*.c "$HERE"/libpkg/*.h $TLS_SRC "$HERE"/pkgmanager/*.c "$HERE"/pkgmanager/*.h \
               "$HERE"/../third_party/zunekit/*.c "$HERE"/../third_party/zunekit/*.h \
           | shasum -a 256 | cut -c1-16)
echo "build id $BUILD_ID  (PkgManager, ABIv11 / AROS One)"

"$TC/x86_64-aros-gcc" -O2 -Wall -Wextra -std=gnu99 $EXTRA_CFLAGS \
    -DPKG_BUILD_ID='"'"$BUILD_ID"'"' \
    -DPKG_TOOLCHAIN='"'"${TC_NAME:-$(basename "$TC")}"'"' \
    -DPKG_SDK='"'"${SDK_NAME:-$(basename "$(dirname "$SDK")")/$(basename "$SDK")}"'"' \
    -DPKG_ABI='"v11"' \
    -DPKG_CC="\"$("$TC/x86_64-aros-gcc" -dumpversion)\"" \
    -I"$SDK/include" $TLS_CFLAGS -DPKG_TLS='"'"$TLS"'"' \
    -DLINKTEXT_EMBEDDED -I"$HERE/../third_party/zunekit" \
    "$HERE"/libpkg/*.c "$HERE"/pkgmanager/*.c "$HERE"/../third_party/zunekit/*.c $TLS_SRC \
    "$SDK/lib/libz.static.a" $TLS_LIBS -L"$SDK/lib" \
    -o "$OUT"
ls -l "$OUT"
