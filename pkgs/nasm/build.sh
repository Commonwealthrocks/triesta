#!/bin/sh
## pkgs/nasm/build.sh
## last updated: 21/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/nasm"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/nasm-$VER.tar.xz"
URL="https://www.nasm.us/pub/nasm/releasebuilds/$VER/nasm-$VER.tar.xz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_nasm"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/nasm-$VER"
for sub in "$SRC/autoconf/helpers/config.sub" "$SRC/config.sub"; do
    if [ -f "$sub" ]; then
        sed -i 's/minix\*/minix* | triesta*/g' "$sub"
    fi
done
(
    cd "$SRC"
    PATH="$TC_CROSS:$PATH" \
    CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
    AR="x86_64-pc-triesta-ar" \
    RANLIB="x86_64-pc-triesta-ranlib" \
    CFLAGS="-O2" \
    LDFLAGS="--sysroot=$SYSROOT" \
    ./configure \
        --host=x86_64-pc-triesta \
        --build=x86_64-linux-gnu \
        --prefix=/usr
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" nasm ndisasm
    mkdir -p "$OUT_DIR/usr/bin"
    cp "$SRC/nasm" "$OUT_DIR/usr/bin/nasm"
    cp "$SRC/ndisasm" "$OUT_DIR/usr/bin/ndisasm"
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/nasm" "$OUT_DIR/usr/bin/ndisasm" || true
)
rm -rf "$WORK"

## end