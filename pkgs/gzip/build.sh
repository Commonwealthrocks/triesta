#!/bin/sh
## pkgs/gzip/build.sh
## last updated: 27/11/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/gzip"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/gzip-$VER.tar.xz"
URL="https://ftp.gnu.org/gnu/gzip/gzip-$VER.tar.xz"
if [ ! -f "$TARBALL" ]; then
    mkdir -p "$TC_SRC"
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_gzip"
BLD="/tmp/_triesta_bld_gzip"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/gzip-$VER"
if ! grep -q "triesta\*" "$SRC/build-aux/config.sub"; then
    sed -i 's/| fiwix\* /| fiwix* | triesta* /' "$SRC/build-aux/config.sub"
fi
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    gl_cv_func_fflush_stdin=yes \
    gl_cv_func_fpurge_works=yes \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --prefix=/usr \
        --disable-year2038 \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        STRIP="x86_64-pc-triesta-strip" \
        CFLAGS="-O2 -DGNU_STANDARD=0"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
    for alias in gunzip zcat uncompress; do
        ln -f "$OUT_DIR/usr/bin/gzip" "$OUT_DIR/usr/bin/$alias"
    done
)

## end