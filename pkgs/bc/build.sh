#!/bin/sh
## pkgs/bc/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/bc"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/bc-$VER.tar.xz"
URL="https://github.com/gavinhoward/bc/releases/download/$VER/bc-$VER.tar.xz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_bc"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/bc-$VER"
(
    cd "$SRC"
    PATH="$TC_CROSS:$PATH" \
    CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
    HOSTCC="gcc" \
    CFLAGS="-O2" \
    LDFLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib" \
    PREFIX="/usr" \
    DESTDIR="$OUT_DIR" \
    ./configure.sh --disable-generated-tests --disable-nls --disable-man-pages --opt=2 --prefix=/usr
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
    rm -rf "$OUT_DIR/usr/share"
    for b in bc dc; do
        [ -f "$OUT_DIR/usr/bin/$b" ] && "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/$b" || true
    done
)
rm -rf "$WORK"

## end