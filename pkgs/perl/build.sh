#!/bin/sh
## pkgs/perl/build.sh
## last updated: 20/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/perl"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
CROSS_VER="1.6.2"
TARBALL="$TC_SRC/perl-$VER.tar.gz"
CROSS_TARBALL="$TC_SRC/perl-cross-$CROSS_VER.tar.gz"
URL="https://www.cpan.org/src/5.0/perl-$VER.tar.gz"
CROSS_URL="https://github.com/arsv/perl-cross/releases/download/$CROSS_VER/perl-cross-$CROSS_VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
if [ ! -f "$CROSS_TARBALL" ]; then
    curl -fL --retry 3 -o "$CROSS_TARBALL" "$CROSS_URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_perl"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/perl-$VER"
tar --strip-components=1 -xf "$CROSS_TARBALL" -C "$SRC"
sed -i 's/-minix\*/-minix* | -triesta*/g; s/| minix\*/| minix* | triesta*/g; s/minix\*/minix* | triesta*/g' "$SRC/cnf/config.sub"
cat > "$SRC/cnf/hints/triesta" <<'EOF'
# TriestaOS hints for perl-cross
d_voidsig='define'
d_nanosleep='define'
d_clock_gettime='define'
d_clock_getres='define'
d_clock_nanosleep='undef'
d_clock='define'
d_drand48_r='undef'
d_drand48proto='define'
d_gethostprotos='define'
d_getservprotos='define'
d_getnetprotos='undef'
d_getprotoprotos='undef'
usemallocwrap='define'
libswanted='m pthread dl'
d_procselfexe='define'
procselfexe='"/proc/self/exe"'
st_ino_sign=1
st_ino_size=8
d_fcntl_can_lock='define'
EOF
(
    cd "$SRC"
    PATH="$TC_CROSS:$PATH" \
    ./configure \
        --target=x86_64-pc-triesta \
        --prefix=/usr \
        --sysroot="$SYSROOT" \
        -Dcc="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        -Dar="x86_64-pc-triesta-ar" \
        -Dranlib="x86_64-pc-triesta-ranlib" \
        -Dreadelf="x86_64-pc-triesta-readelf" \
        -Dobjdump="x86_64-pc-triesta-objdump" \
        -Dnm="x86_64-pc-triesta-nm" \
        -Dccflags="-O2" \
        -Dosname=triesta \
        -Duseshrplib=false \
        --disable-mod=XS/APItest,XS/Typemap
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
    if [ -f "$OUT_DIR/usr/bin/perl" ]; then
        "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/perl" || true
    fi
    find "$OUT_DIR/usr/lib/perl5" -name '*.so' -exec "$TC_CROSS/x86_64-pc-triesta-strip" --strip-unneeded {} + 2>/dev/null || true
    rm -rf "$OUT_DIR/usr/share/man" "$OUT_DIR/usr/man"
)
rm -rf "$WORK"

## end