#!/bin/sh
## pkgs/zstd/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/zstd"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/zstd-$VER.tar.gz"
URL="https://github.com/facebook/zstd/releases/download/v$VER/zstd-$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_zstd"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR/usr/bin" "$OUT_DIR/usr/include" "$OUT_DIR/usr/lib/pkgconfig"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/zstd-$VER"
(
    cd "$SRC"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" -C lib \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        CFLAGS="-O2 -pthread" \
        LDFLAGS="--sysroot=$SYSROOT -pthread" \
        PREFIX=/usr \
        libzstd.a libzstd.pc
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" -C programs \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        CFLAGS="-O2 -pthread" \
        LDFLAGS="--sysroot=$SYSROOT -pthread" \
        HAVE_ZLIB=0 HAVE_LZMA=0 HAVE_LZ4=0 HAVE_PTHREAD=1 \
        zstd
    cp "$SRC/programs/zstd" "$OUT_DIR/usr/bin/zstd"
    ln -f "$OUT_DIR/usr/bin/zstd" "$OUT_DIR/usr/bin/unzstd"
    ln -f "$OUT_DIR/usr/bin/zstd" "$OUT_DIR/usr/bin/zstdcat"
    cp "$SRC/lib/zstd.h" "$SRC/lib/zstd_errors.h" "$SRC/lib/zdict.h" "$OUT_DIR/usr/include/"
    cp "$SRC/lib/libzstd.a" "$OUT_DIR/usr/lib/libzstd.a"
    cp "$SRC/lib/libzstd.pc" "$OUT_DIR/usr/lib/pkgconfig/libzstd.pc"
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/zstd" || true
)
rm -rf "$WORK"

## end