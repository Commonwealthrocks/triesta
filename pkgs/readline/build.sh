#!/bin/sh
## pkgs/readline/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/readline"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/readline-$VER.tar.gz"
URL="https://ftp.gnu.org/gnu/readline/readline-$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_readline"
BLD="/tmp/_triesta_bld_readline"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/readline-$VER"
for sub in "$SRC/support/config.sub" "$SRC/config.sub"; do
    if [ -f "$sub" ] && ! grep -q "triesta\*" "$sub"; then
        sed -i 's/minix\*/minix* | triesta*/g; s/-netbsd\*/-netbsd* | -triesta*/g' "$sub"
    fi
done
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    bash_cv_wcwidth_broken=no \
    bash_cv_func_sigsetjmp=present \
    bash_cv_must_reinstall_sighandlers=no \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --build=x86_64-linux-gnu \
        --prefix=/usr \
        --enable-static \
        --disable-shared \
        --with-curses \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        CFLAGS="-O2 -fPIC" \
        LDFLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" static
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install-static install-headers
    rm -rf "$OUT_DIR/usr/share"
    mkdir -p "$OUT_DIR/usr/lib/pkgconfig"
    cat > "$OUT_DIR/usr/lib/pkgconfig/readline.pc" <<EOF
prefix=/usr
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: Readline
Description: GNU Readline library for command line editing
Version: $VER
Libs: -L\${libdir} -lreadline -lncursesw
Cflags: -I\${includedir}
EOF
)
rm -rf "$WORK" "$BLD"

## end
