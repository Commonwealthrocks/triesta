#!/bin/sh
## pkgs/make/build.sh
## last updated: 28/11/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/make/usr/bin"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
PREBUILT="${TRIESTA_MAKE_PREBUILT:-$HOME/triesta-toolchain/build/make/make}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
sfp_() {
    mkdir -p "$OUT_DIR"
    cp -a "$PREBUILT" "$OUT_DIR/make"
}
mk_from_src() {
    TARBALL="$TC_SRC/make-$VER.tar.gz"
    [ -f "$TARBALL" ] || { echo "missing $TARBALL"; exit 1; }
    WORK="$OBJ_DIR/pkgs/_src_make"
    BLD="$OBJ_DIR/pkgs/_bld_make"
    rm -rf "$WORK" "$BLD"
    mkdir -p "$WORK" "$BLD"
    tar -xzf "$TARBALL" -C "$WORK"
    (
        cd "$BLD"
        PATH="$TC_CROSS:$PATH" \
        "$WORK/make-$VER/configure" \
            --host=x86_64-pc-triesta \
            --prefix=/usr \
            --disable-nls \
            CC=x86_64-pc-triesta-gcc \
            CFLAGS="-O2"
        PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
        mkdir -p "$OUT_DIR"
        cp -a "$BLD/make" "$OUT_DIR/make"
    )
}
if [ "${FORCE_BUILD:-0}" != "1" ] && [ -f "$PREBUILT" ]; then
    sfp_
else
    mk_from_src
fi

## end