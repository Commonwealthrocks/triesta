#!/bin/sh
## pkgs/flex/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/flex"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/flex-$VER.tar.gz"
URL="https://github.com/westes/flex/releases/download/v$VER/flex-$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_flex"
BLD="/tmp/_triesta_bld_flex"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/flex-$VER"
for sub in "$SRC/build-aux/config.sub" "$SRC/config.sub"; do
    if [ -f "$sub" ] && ! grep -q "triesta\*" "$sub"; then
        sed -i 's/-netbsd\*/-netbsd* | -triesta*/g; s/minix\*/minix* | triesta*/g' "$sub"
    fi
done
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    ac_cv_func_malloc_0_nonnull=yes \
    ac_cv_func_realloc_0_nonnull=yes \
    M4=/usr/bin/m4 \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --build=x86_64-linux-gnu \
        --prefix=/usr \
        --disable-nls \
        --disable-shared \
        --enable-static \
        --disable-bootstrap \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        CC_FOR_BUILD="gcc" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        CFLAGS="-O2" \
        LDFLAGS="--sysroot=$SYSROOT"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" SUBDIRS="src"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" SUBDIRS="src" install
    ln -f "$OUT_DIR/usr/bin/flex" "$OUT_DIR/usr/bin/lex"
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/flex" || true
)
rm -rf "$WORK" "$BLD"

## end