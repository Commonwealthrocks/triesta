#!/bin/sh
## pkgs/file/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/file"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/file-$VER.tar.gz"
URL="https://astron.com/pub/file/file-$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_file"
HOST_BLD="/tmp/_triesta_host_file"
BLD="/tmp/_triesta_bld_file"
rm -rf "$WORK" "$HOST_BLD" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$HOST_BLD" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/file-$VER"
for sub in "$SRC/config.sub" "$SRC/build-aux/config.sub"; do
    if [ -f "$sub" ] && ! grep -q "triesta\*" "$sub"; then
        sed -i 's/minix\*/minix* | triesta*/g; s/-netbsd\*/-netbsd* | -triesta*/g' "$sub"
    fi
done
## build matching host file tool to compile magic.mgc cleanly
(
    cd "$HOST_BLD"
    "$SRC/configure" --disable-shared --enable-static --disable-libseccomp --disable-bzlib --disable-xzlib --disable-zstdlib --disable-lzlib
    make -j"$(nproc)" -C src
)
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --build=x86_64-linux-gnu \
        --prefix=/usr \
        --disable-shared \
        --enable-static \
        --disable-libseccomp \
        --disable-lzlib \
        --enable-zlib \
        --enable-bzlib \
        --enable-xzlib \
        --enable-zstdlib \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        CFLAGS="-O2" \
        CPPFLAGS="-I$SYSROOT/usr/include" \
        LDFLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib" \
        LIBS="-lz -lbz2 -llzma -lzstd -lpthread"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" FILE_COMPILE="$HOST_BLD/src/file"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" FILE_COMPILE="$HOST_BLD/src/file" install
    rm -rf "$OUT_DIR/usr/share/man"
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/file" || true
)
rm -rf "$WORK" "$HOST_BLD" "$BLD"

## end