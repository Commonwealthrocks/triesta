#!/bin/sh
## pkgs/bzip2/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/bzip2"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/bzip2-$VER.tar.gz"
URL="https://sourceware.org/pub/bzip2/bzip2-$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_bzip2"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR/usr/bin" "$OUT_DIR/usr/include" "$OUT_DIR/usr/lib/pkgconfig"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/bzip2-$VER"
(
    cd "$SRC"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        CFLAGS="-O2 -Wall -Winline -D_FILE_OFFSET_BITS=64" \
        LDFLAGS="--sysroot=$SYSROOT" \
        libbz2.a bzip2 bzip2recover
    cp "$SRC/bzip2" "$OUT_DIR/usr/bin/bzip2"
    cp "$SRC/bzip2recover" "$OUT_DIR/usr/bin/bzip2recover"
    ln -f "$OUT_DIR/usr/bin/bzip2" "$OUT_DIR/usr/bin/bunzip2"
    ln -f "$OUT_DIR/usr/bin/bzip2" "$OUT_DIR/usr/bin/bzcat"
    cp "$SRC/bzlib.h" "$OUT_DIR/usr/include/bzlib.h"
    cp "$SRC/libbz2.a" "$OUT_DIR/usr/lib/libbz2.a"
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/bzip2" "$OUT_DIR/usr/bin/bzip2recover" || true
)
cat > "$OUT_DIR/usr/lib/pkgconfig/bzip2.pc" <<EOF
prefix=/usr
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: bzip2
Description: Lossless, block-sorting data compression
Version: $VER
Libs: -L\${libdir} -lbz2
Cflags: -I\${includedir}
EOF
rm -rf "$WORK"

## end