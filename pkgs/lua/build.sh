#!/bin/sh
## pkgs/lua/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/lua"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/lua-$VER.tar.gz"
URL="https://www.lua.org/ftp/lua-$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_lua"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR/usr/bin" "$OUT_DIR/usr/include" "$OUT_DIR/usr/lib/pkgconfig"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/lua-$VER"
(
    cd "$SRC/src"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar rcu" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        MYCFLAGS="-O2 -DLUA_USE_POSIX -DLUA_USE_DLOPEN" \
        MYLDFLAGS="--sysroot=$SYSROOT -Wl,-E" \
        MYLIBS="-ldl -lm" \
        a lua luac
    cp "$SRC/src/lua" "$SRC/src/luac" "$OUT_DIR/usr/bin/"
    cp "$SRC/src/liblua.a" "$OUT_DIR/usr/lib/"
    cp "$SRC/src/lua.h" "$SRC/src/luaconf.h" "$SRC/src/lualib.h" "$SRC/src/lauxlib.h" "$SRC/src/lua.hpp" "$OUT_DIR/usr/include/"
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/bin/lua" "$OUT_DIR/usr/bin/luac" || true
)
cat > "$OUT_DIR/usr/lib/pkgconfig/lua.pc" <<EOF
prefix=/usr
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: Lua
Description: An extensible extension language (mouthful)
Version: $VER
Libs: -L\${libdir} -llua -lm -ldl
Cflags: -I\${includedir}
EOF
rm -rf "$WORK"

## end