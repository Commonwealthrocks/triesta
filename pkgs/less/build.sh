#!/bin/sh
## pkgs/less/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/less"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/less-$VER.tar.gz"
URL="https://www.greenwoodsoftware.com/less/less-$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_less"
BLD="/tmp/_triesta_bld_less"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/less-$VER"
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
        --with-regex=pcre2 \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        CFLAGS="-O2" \
        CPPFLAGS="-I$SYSROOT/usr/include" \
        LDFLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib" \
        LIBS="-lncursesw -lpcre2-8"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
    rm -rf "$OUT_DIR/usr/share"
    for b in less lessecho lesskey; do
        [ -f "$OUT_DIR/usr/bin/$b" ] && "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/$b" || true
    done
)
rm -rf "$WORK" "$BLD"

## end