#!/bin/sh
## pkgs/socat/build.sh
## last updated: 27/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/socat"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/socat-$VER.tar.gz"
URL="http://www.dest-unreach.org/socat/download/socat-$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_socat"
BLD="/tmp/_triesta_bld_socat"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/socat-$VER"
for sub in "$SRC/config.sub" "$SRC/build-aux/config.sub"; do
    if [ -f "$sub" ] && ! grep -q "triesta\*" "$sub"; then
        sed -i 's/minix\*/minix* | triesta*/g; s/-netbsd\*/-netbsd* | -triesta*/g' "$sub"
    fi
done
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    ac_cv_have_z_modifier=yes \
    sc_cv_sys_crdly_shift=9 \
    sc_cv_sys_tabdly_shift=11 \
    sc_cv_sys_csize_shift=4 \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --build=x86_64-linux-gnu \
        --prefix=/usr \
        --disable-openssl \
        --disable-fips \
        --disable-libwrap \
        --disable-ip6 \
        --disable-rawip \
        --disable-interface \
        --disable-tun \
        --disable-sctp \
        --disable-vsock \
        --disable-posixmq \
        --disable-namespaces \
        --disable-fs \
        --disable-resolve \
        --enable-readline \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        CFLAGS="-O2" \
        CPPFLAGS="-I$SYSROOT/usr/include" \
        LDFLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib" \
        LIBS="-lreadline -lncursesw -lm -lpthread"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" socat procan filan
    mkdir -p "$OUT_DIR/usr/bin"
    cp socat procan filan "$OUT_DIR/usr/bin/"
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/socat" "$OUT_DIR/usr/bin/procan" "$OUT_DIR/usr/bin/filan" || true
)
rm -rf "$WORK" "$BLD"

## end