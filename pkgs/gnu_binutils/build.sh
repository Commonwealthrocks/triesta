#!/bin/sh
## pkgs/gnu_binutils/build.sh
## last updated: 18/11/2026
set -eu

PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/gnu_binutils/usr"
SRC_PKG="${TRIESTA_TOOLCHAIN_PKG:-$HOME/triesta-toolchain/target-pkg/usr}"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/bin}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"

BINUTILS_TOOLS="addr2line ar as c++filt elfedit ld ld.bfd nm objcopy objdump ranlib readelf size strings strip"

stage_from_prebuilt() {
    mkdir -p "$OUT_DIR/bin" "$OUT_DIR/x86_64-pc-triesta"
    for tool in $BINUTILS_TOOLS; do
        if [ -f "$SRC_PKG/bin/$tool" ]; then
            cp -a "$SRC_PKG/bin/$tool" "$OUT_DIR/bin/$tool"
        fi
    done
    if [ -d "$SRC_PKG/x86_64-pc-triesta" ]; then
        cp -a "$SRC_PKG/x86_64-pc-triesta/." "$OUT_DIR/x86_64-pc-triesta/"
    fi
}

build_from_source() {
    TARBALL="$TC_SRC/binutils-$VER.tar.xz"
    [ -f "$TARBALL" ] || { echo "missing $TARBALL"; exit 1; }
    WORK="$OBJ_DIR/pkgs/_src_binutils"
    BLD="$OBJ_DIR/pkgs/_bld_binutils"
    rm -rf "$WORK" "$BLD"
    mkdir -p "$WORK" "$BLD"
    tar -xf "$TARBALL" -C "$WORK"
    patch -d "$WORK/binutils-$VER" -p1 < "$PKG_DIR/patches/binutils-$VER-triesta.patch"
    cp "$PKG_DIR/overlay/ld/emulparams/elf_x86_64_triesta.sh" \
       "$WORK/binutils-$VER/ld/emulparams/"
    (
        cd "$BLD"
        PATH="$TC_CROSS:$PATH" \
        "$WORK/binutils-$VER/configure" \
            --build=x86_64-linux-gnu \
            --host=x86_64-pc-triesta \
            --target=x86_64-pc-triesta \
            --prefix=/usr \
            --with-sysroot=/ \
            --disable-nls \
            --disable-werror \
            --disable-gprofng \
            --enable-initfini-array=yes \
            CC=x86_64-pc-triesta-gcc \
            CXX=x86_64-pc-triesta-g++ \
            AR=x86_64-pc-triesta-ar \
            RANLIB=x86_64-pc-triesta-ranlib \
            LD=x86_64-pc-triesta-ld \
            AS=x86_64-pc-triesta-as \
            STRIP=x86_64-pc-triesta-strip \
            CFLAGS=-O2 CXXFLAGS=-O2 MAKEINFO=true
        PATH="$TC_CROSS:$PATH" make -j4
        PATH="$TC_CROSS:$PATH" make DESTDIR="$OBJ_DIR/pkgs/gnu_binutils" install
    )
}

rm -rf "$OUT_DIR"
if [ "${REBUILD_TOOLCHAIN:-0}" = "1" ]; then
    build_from_source
elif [ -d "$SRC_PKG/bin" ]; then
    stage_from_prebuilt
else
    echo "note: $SRC_PKG not found; skipping gnu_binutils staging"
    mkdir -p "$OUT_DIR"
fi

## end
