#!/bin/sh
## pkgs/libarchive/build.sh
## last updated: 27/11/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/libarchive"
XZ_OUT="$OBJ_DIR/pkgs/xz/usr"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/libarchive-$VER.tar.xz"
URL="https://github.com/libarchive/libarchive/releases/download/v$VER/libarchive-$VER.tar.xz"
if [ ! -f "$TARBALL" ]; then
    mkdir -p "$TC_SRC"
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_libarchive"
BLD="/tmp/_triesta_bld_libarchive"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/libarchive-$VER"
if ! grep -q "triesta\*" "$SRC/build/autoconf/config.sub"; then
    sed -i 's/| fiwix\* /| fiwix* | triesta* /' "$SRC/build/autoconf/config.sub"
fi
EXTRA_INC=""
EXTRA_LIB=""
if [ -d "$XZ_OUT/include" ]; then
    EXTRA_INC="-I$XZ_OUT/include"
fi
if [ -d "$XZ_OUT/lib" ]; then
    EXTRA_LIB="-L$XZ_OUT/lib"
fi
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --prefix=/usr \
        --sysconfdir=/System/Configuration \
        --enable-bsdtar \
        --enable-bsdcpio \
        --disable-bsdcat \
        --disable-bsdunzip \
        --disable-acl \
        --disable-xattr \
        --disable-nls \
        --without-bz2lib \
        --without-zstd \
        --without-lz4 \
        --without-lzo2 \
        --without-libb2 \
        --without-iconv \
        --without-xml2 \
        --without-expat \
        --without-openssl \
        --without-mbedtls \
        --without-nettle \
        --with-zlib \
        --with-lzma \
        --enable-static \
        --disable-shared \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        STRIP="x86_64-pc-triesta-strip" \
        CPPFLAGS="$EXTRA_INC" \
        CFLAGS="-O2" \
        LDFLAGS="$EXTRA_LIB"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
)

## end