#!/bin/sh
## pkgs/xz/build.sh
## last updated: 27/11/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/xz"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/xz-$VER.tar.xz"
URL="https://github.com/tukaani-project/xz/releases/download/v$VER/xz-$VER.tar.xz"
if [ ! -f "$TARBALL" ]; then
    mkdir -p "$TC_SRC"
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_xz"
BLD="/tmp/_triesta_bld_xz"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/xz-$VER"
if ! grep -q "triesta\*" "$SRC/build-aux/config.sub"; then
    sed -i 's/| fiwix\* /| fiwix* | triesta* /' "$SRC/build-aux/config.sub"
fi
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --prefix=/usr \
        --sysconfdir=/System/Configuration \
        --disable-nls \
        --disable-threads \
        --enable-sandbox=no \
        --disable-doc \
        --disable-scripts \
        --enable-static \
        --disable-shared \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        STRIP="x86_64-pc-triesta-strip" \
        CFLAGS="-O2"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
)

## end