#!/bin/sh
## pkgs/vim/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/vim"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/vim-$VER.tar.gz"
URL="https://github.com/vim/vim/archive/refs/tags/v$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_vim"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/vim-$VER"
for sub in $(find "$SRC" -name config.sub); do
    if ! grep -q "triesta\*" "$sub"; then
        sed -i 's/minix\*/minix* | triesta*/g; s/-netbsd\*/-netbsd* | -triesta*/g' "$sub"
    fi
done
(
    cd "$SRC"
    PATH="$TC_CROSS:$PATH" \
    vim_cv_toupper_broken=no \
    vim_cv_terminfo=yes \
    vim_cv_tgetent=zero \
    vim_cv_tty_group=world \
    vim_cv_tty_mode=0620 \
    vim_cv_getcwd_broken=no \
    vim_cv_stat_ignores_slash=no \
    vim_cv_memmove_handles_overlap=yes \
    vim_cv_bcopy_handles_overlap=yes \
    vim_cv_memcpy_handles_overlap=yes \
    ac_cv_sizeof_int=4 \
    ac_cv_small_wchar_t=no \
    ./configure \
        --host=x86_64-pc-triesta \
        --build=x86_64-linux-gnu \
        --prefix=/usr \
        --with-features=normal \
        --with-tlib=ncursesw \
        --disable-gui \
        --without-x \
        --disable-nls \
        --disable-gpm \
        --disable-sysmouse \
        --disable-selinux \
        --disable-canberra \
        --disable-libsodium \
        --disable-smack \
        --enable-multibyte \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        CFLAGS="-O2" \
        CPPFLAGS="-I$SYSROOT/usr/include -I$SYSROOT/usr/include/ncursesw" \
        LDFLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib" \
        LIBS="-lncursesw -lm"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" STRIP="$TC_CROSS/x86_64-pc-triesta-strip"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" STRIP="$TC_CROSS/x86_64-pc-triesta-strip" install
    rm -rf "$OUT_DIR/usr/share/man" \
           "$OUT_DIR/usr/share/vim/vim91/doc" \
           "$OUT_DIR/usr/share/vim/vim91/tutor" \
           "$OUT_DIR/usr/share/vim/vim91/spell" \
           "$OUT_DIR/usr/share/vim/vim91/keymap" \
           "$OUT_DIR/usr/share/vim/vim91/lang" \
           "$OUT_DIR/usr/share/applications" \
           "$OUT_DIR/usr/share/icons"
    for b in vim xxd; do
        [ -f "$OUT_DIR/usr/bin/$b" ] && "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/$b" || true
    done
)
rm -rf "$WORK"

## end