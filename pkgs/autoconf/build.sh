#!/bin/sh
## pkgs/autoconf/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/autoconf"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/autoconf-$VER.tar.xz"
URL="https://ftp.gnu.org/gnu/autoconf/autoconf-$VER.tar.xz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_autoconf"
BLD="/tmp/_triesta_bld_autoconf"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/autoconf-$VER"
for sub in "$SRC/build-aux/config.sub" "$SRC/config.sub"; do
    if [ -f "$sub" ] && ! grep -q "triesta\*" "$sub"; then
        sed -i 's/minix\*/minix* | triesta*/g' "$sub"
    fi
done
(
    cd "$BLD"
    PERL=/usr/bin/perl \
    M4=/usr/bin/m4 \
    "$SRC/configure" \
        --prefix=/usr
    make -j"$(nproc)"
    make DESTDIR="$OUT_DIR" install
)
rm -rf "$WORK" "$BLD"

## end