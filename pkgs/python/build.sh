#!/bin/sh
## pkgs/python/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/python"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/Python-$VER.tar.xz"
URL="https://www.python.org/ftp/python/$VER/Python-$VER.tar.xz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_python"
BLD="/tmp/_triesta_bld_python"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/Python-$VER"
for sub in "$SRC/config.sub" "$SRC/build-aux/config.sub"; do
    if [ -f "$sub" ] && ! grep -q "triesta\*" "$sub"; then
        sed -i 's/minix\*/minix* | triesta*/g; s/-netbsd\*/-netbsd* | -triesta*/g' "$sub"
    fi
done
python3 - "$SRC/configure" <<'PYEOF'
import sys
p = sys.argv[1]
s = open(p, "r", encoding="utf-8").read()
needle = '\t*-*-linux*)\n\t\tac_sys_system=Linux\n\t\t;;'
add = needle + '\n\t*-*-triesta*)\n\t\tac_sys_system=Triesta\n\t\t;;'
if '*-*-triesta*)' not in s:
    assert needle in s, "missing host case in configure"
    s = s.replace(needle, add, 1)
needle2 = '\twasm32-*-* | wasm64-*-*)\n\t\t_host_ident=$host_cpu\n\t\t;;'
add2 = needle2 + '\n\t*-*-triesta*)\n\t\t_host_ident=$host_cpu\n\t\t;;'
if needle2 in s:
    s = s.replace(needle2, add2, 1)
s = s.replace('Linux*|GNU*|QNX*|VxWorks*|Haiku*)', 'Linux*|GNU*|QNX*|VxWorks*|Haiku*|Triesta*)')
s = s.replace('Linux*|GNU*|QNX*|VxWorks*)', 'Linux*|GNU*|QNX*|VxWorks*|Triesta*)')
s = s.replace('Linux*|GNU*|Haiku*)', 'Linux*|GNU*|Haiku*|Triesta*)')
s = s.replace('Linux*|GNU*)', 'Linux*|GNU*|Triesta*)')
open(p, "w", encoding="utf-8").write(s)
PYEOF
(
    cd "$BLD"
    PATH="$TC_CROSS:$PATH" \
    PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib/pkgconfig" \
    PKG_CONFIG_SYSROOT_DIR="$SYSROOT" \
    ac_cv_file__dev_ptmx=yes \
    ac_cv_file__dev_ptc=no \
    ac_cv_buggy_getaddrinfo=no \
    ac_cv_working_tzset=yes \
    ac_cv_have_long_long_format=yes \
    ac_cv_pthread_is_default=yes \
    ac_cv_posix_semaphores_enabled=yes \
    ac_cv_broken_sem_getvalue=no \
    ZLIB_CFLAGS="-I$SYSROOT/usr/include" \
    ZLIB_LIBS="-L$SYSROOT/usr/lib -lz" \
    BZIP2_CFLAGS="-I$SYSROOT/usr/include" \
    BZIP2_LIBS="-L$SYSROOT/usr/lib -lbz2" \
    LIBLZMA_CFLAGS="-I$SYSROOT/usr/include" \
    LIBLZMA_LIBS="-L$SYSROOT/usr/lib -llzma" \
    LIBSQLITE3_CFLAGS="-I$SYSROOT/usr/include" \
    LIBSQLITE3_LIBS="-L$SYSROOT/usr/lib -lsqlite3 -lpthread -lm" \
    LIBFFI_CFLAGS="-I$SYSROOT/usr/include" \
    LIBFFI_LIBS="-L$SYSROOT/usr/lib -lffi" \
    LIBEXPAT_CFLAGS="-I$SYSROOT/usr/include" \
    LIBEXPAT_LIBS="-L$SYSROOT/usr/lib -lexpat" \
    LIBREADLINE_CFLAGS="-I$SYSROOT/usr/include" \
    LIBREADLINE_LIBS="-L$SYSROOT/usr/lib -lreadline -lncursesw" \
    "$SRC/configure" \
        --host=x86_64-pc-triesta \
        --build=x86_64-linux-gnu \
        --with-build-python=/usr/bin/python3 \
        --prefix=/usr \
        --disable-shared \
        --disable-ipv6 \
        --without-ensurepip \
        --without-doc-strings \
        --with-system-expat \
        --with-builtin-hashlib-hashes=md5,sha1,sha2,sha3,blake2 \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        CXX="x86_64-pc-triesta-g++ --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        READELF="x86_64-pc-triesta-readelf" \
        CFLAGS="-O2" \
        CPPFLAGS="-I$SYSROOT/usr/include" \
        LDFLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib -Wl,-E" \
        LIBS="-lpthread -lm -ldl"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
    PATH="$TC_CROSS:$PATH" make DESTDIR="$OUT_DIR" install
    ## obliterate bloated testsuite and GUI libs (TriestaOS is headless :P)
    rm -rf "$OUT_DIR/usr/lib/python3.13/test" \
           "$OUT_DIR/usr/lib/python3.13/idlelib" \
           "$OUT_DIR/usr/lib/python3.13/tkinter" \
           "$OUT_DIR/usr/lib/python3.13/turtledemo" \
           "$OUT_DIR/usr/lib/python3.13/ensurepip" \
           "$OUT_DIR/usr/lib/python3.13/config-3.13"* \
           "$OUT_DIR/usr/lib/libpython3.13.a" \
           "$OUT_DIR/usr/share"
    rm -f "$OUT_DIR/usr/lib/python3.13/lib-dynload/"_test*.so \
          "$OUT_DIR/usr/lib/python3.13/lib-dynload/"_ctypes_test*.so \
          "$OUT_DIR/usr/lib/python3.13/lib-dynload/"_xxtestfuzz*.so \
          "$OUT_DIR/usr/lib/python3.13/lib-dynload/"xxlimited*.so \
          "$OUT_DIR/usr/bin/idle3"*
    if [ -f "$OUT_DIR/usr/bin/python3.13-config" ]; then
        sed -i 's|^prefix_real=.*|prefix_real="/usr"|' "$OUT_DIR/usr/bin/python3.13-config"
    fi
    find "$OUT_DIR/usr/lib/python3.13" -name "__pycache__" -type d -exec rm -rf {} + 2>/dev/null || true
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/python3.13" || true
    find "$OUT_DIR/usr/lib/python3.13/lib-dynload" -name "*.so" -exec "$TC_CROSS/x86_64-pc-triesta-strip" {} + 2>/dev/null || true
)
rm -rf "$WORK" "$BLD"

## end