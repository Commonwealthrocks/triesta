#!/bin/sh
## pkgs/gcc/build.sh
## last updated: 18/11/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/gcc/usr"
SRC_PKG="${TRIESTA_TOOLCHAIN_PKG:-$HOME/triesta-toolchain/target-pkg/usr}"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/bin}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
GCC_TOOLS="c++ cpp g++ gcc gcc-ar gcc-nm gcc-ranlib x86_64-pc-triesta-c++ x86_64-pc-triesta-g++ x86_64-pc-triesta-gcc x86_64-pc-triesta-gcc-$VER x86_64-pc-triesta-gcc-ar x86_64-pc-triesta-gcc-nm x86_64-pc-triesta-gcc-ranlib"
stage_from_prebuilt() {
    mkdir -p "$OUT_DIR/bin" "$OUT_DIR/include" "$OUT_DIR/lib" "$OUT_DIR/libexec"
    for tool in $GCC_TOOLS; do
        if [ -f "$SRC_PKG/bin/$tool" ]; then
            cp -a "$SRC_PKG/bin/$tool" "$OUT_DIR/bin/$tool"
        fi
    done
    if [ -d "$SRC_PKG/include" ]; then
        cp -a "$SRC_PKG/include/." "$OUT_DIR/include/"
    fi
    if [ -d "$SRC_PKG/lib" ]; then
        cp -a "$SRC_PKG/lib/." "$OUT_DIR/lib/"
    fi
    if [ -d "$SRC_PKG/libexec" ]; then
        cp -a "$SRC_PKG/libexec/." "$OUT_DIR/libexec/"
    fi
}
build_from_source() {
    TARBALL="$TC_SRC/gcc-$VER.tar.xz"
    [ -f "$TARBALL" ] || { echo "missing $TARBALL"; exit 1; }
    WORK="$OBJ_DIR/pkgs/_src_gcc"
    BLD="$OBJ_DIR/pkgs/_bld_gcc"
    rm -rf "$WORK" "$BLD"
    mkdir -p "$WORK" "$BLD"
    tar -xf "$TARBALL" -C "$WORK"
    patch -d "$WORK/gcc-$VER" -p1 < "$PKG_DIR/patches/gcc-$VER-triesta.patch"
    cp "$PKG_DIR/overlay/gcc/config/triesta.h" "$WORK/gcc-$VER/gcc/config/"
    (
        cd "$WORK/gcc-$VER/libstdc++-v3"
        autoconf
    )
    (
        cd "$BLD"
        PATH="$TC_CROSS:$PATH" \
        "$WORK/gcc-$VER/configure" \
            --build=x86_64-linux-gnu \
            --host=x86_64-pc-triesta \
            --target=x86_64-pc-triesta \
            --prefix=/usr \
            --with-sysroot=/ \
            --enable-languages=c,c++ \
            --disable-nls \
            --disable-werror \
            --disable-multilib \
            --disable-shared \
            --disable-bootstrap \
            --disable-lto \
            --disable-plugin \
            --enable-threads=single \
            --enable-initfini-array=yes \
            --disable-libsanitizer \
            --disable-libvtv \
            --disable-libquadmath \
            --disable-libgomp \
            --disable-libssp \
            --disable-libcc1 \
            --without-isl \
            CC=x86_64-pc-triesta-gcc \
            CXX=x86_64-pc-triesta-g++ \
            AR=x86_64-pc-triesta-ar \
            RANLIB=x86_64-pc-triesta-ranlib \
            LD=x86_64-pc-triesta-ld \
            AS=x86_64-pc-triesta-as \
            STRIP=x86_64-pc-triesta-strip \
            CC_FOR_TARGET=x86_64-pc-triesta-gcc \
            CXX_FOR_TARGET=x86_64-pc-triesta-g++ \
            AR_FOR_TARGET=x86_64-pc-triesta-ar \
            RANLIB_FOR_TARGET=x86_64-pc-triesta-ranlib \
            CFLAGS=-O2 CXXFLAGS=-O2 \
            CFLAGS_FOR_TARGET=-O2 CXXFLAGS_FOR_TARGET=-O2 MAKEINFO=true
        PATH="$TC_CROSS:$PATH" make -j4 all-gcc all-target-libgcc all-target-libstdc++-v3
        PATH="$TC_CROSS:$PATH" make DESTDIR="$OBJ_DIR/pkgs/gcc" install-gcc install-target-libgcc install-target-libstdc++-v3
    )
}
rm -rf "$OUT_DIR"
if [ "${REBUILD_TOOLCHAIN:-0}" = "1" ]; then
    build_from_source
elif [ -d "$SRC_PKG/bin" ]; then
    stage_from_prebuilt
else
    echo "note: $SRC_PKG not found; skipping gcc staging"
    mkdir -p "$OUT_DIR"
fi

## end