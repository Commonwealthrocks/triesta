#!/bin/sh
## pkgs/tmux/build.sh
## last updated: 16/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
LE_DIR="$OBJ_DIR/pkgs/libevent/usr"
OUT_DIR="$OBJ_DIR/pkgs/tmux"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
if [ ! -f "$LE_DIR/lib/libevent_core.a" ]; then
    sh "$ROOT_DIR/pkgs/libevent/build.sh"
fi
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/tmux-$VER.tar.gz"
URL="https://github.com/tmux/tmux/releases/download/$VER/tmux-$VER.tar.gz"
if [ ! -f "$TARBALL" ]; then
    mkdir -p "$TC_SRC"
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_tmux"
BLD="/tmp/_triesta_bld_tmux"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/tmux-$VER"
for cs in "$SRC/config.sub" "$SRC/etc/config.sub" "$SRC/build-aux/config.sub"; do
    if [ -f "$cs" ] && ! grep -q "triesta\*" "$cs"; then
        sed -i 's/-minix\*/-minix* | -triesta*/g; s/| minix\*/| minix* | triesta*/g' "$cs"
    fi
done
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --prefix=/usr \
        --disable-utf8proc \
        --disable-systemd \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        STRIP="x86_64-pc-triesta-strip" \
        CFLAGS="-O2" \
        CPPFLAGS="-I$LE_DIR/include -I$SYSROOT/usr/include/ncursesw" \
        LDFLAGS="-L$LE_DIR/lib" \
        LIBEVENT_CFLAGS="-I$LE_DIR/include" \
        LIBEVENT_LIBS="-L$LE_DIR/lib -levent_core" \
        LIBNCURSES_CFLAGS="-I$SYSROOT/usr/include/ncursesw" \
        LIBNCURSES_LIBS="-lncursesw" \
        LIBTINFO_CFLAGS="-I$SYSROOT/usr/include/ncursesw" \
        LIBTINFO_LIBS="-lncursesw" \
        PKG_CONFIG=false
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
)

## end