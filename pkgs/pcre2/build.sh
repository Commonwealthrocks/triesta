#!/bin/sh
## pkgs/pcre2/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/pcre2"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/pcre2-$VER.tar.bz2"
URL="https://github.com/PCRE2Project/pcre2/releases/download/pcre2-$VER/pcre2-$VER.tar.bz2"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_pcre2"
BLD="/tmp/_triesta_bld_pcre2"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/pcre2-$VER"
for sub in "$SRC/config.sub" "$SRC/build-aux/config.sub"; do
    if [ -f "$sub" ] && ! grep -q "triesta\*" "$sub"; then
        sed -i 's/minix\*/minix* | triesta*/g; s/-netbsd\*/-netbsd* | -triesta*/g' "$sub"
    fi
done
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --build=x86_64-linux-gnu \
        --prefix=/usr \
        --disable-shared \
        --enable-static \
        --enable-pcre2-16 \
        --enable-pcre2-32 \
        --enable-unicode \
        --disable-jit \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        CFLAGS="-O2" \
        LDFLAGS="--sysroot=$SYSROOT"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/pcre2grep" "$OUT_DIR/usr/bin/pcre2test" || true
)
rm -rf "$WORK" "$BLD"

## end