#!/bin/sh
## pkgs/lighttpd/build.sh
## last updated: 27/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/lighttpd"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/lighttpd-$VER.tar.xz"
URL="https://download.lighttpd.net/lighttpd/releases-1.4.x/lighttpd-$VER.tar.xz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_lighttpd"
BLD="/tmp/_triesta_bld_lighttpd"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/lighttpd-$VER"
cat > "$SRC/src/plugin-static.h" <<'EOF'
PLUGIN_INIT(mod_rewrite)
PLUGIN_INIT(mod_redirect)
PLUGIN_INIT(mod_access)
PLUGIN_INIT(mod_alias)
PLUGIN_INIT(mod_indexfile)
PLUGIN_INIT(mod_staticfile)
PLUGIN_INIT(mod_setenv)
PLUGIN_INIT(mod_expire)
PLUGIN_INIT(mod_simple_vhost)
PLUGIN_INIT(mod_evhost)
PLUGIN_INIT(mod_fastcgi)
PLUGIN_INIT(mod_scgi)
PLUGIN_INIT(mod_accesslog)
PLUGIN_INIT(mod_ajp13)
PLUGIN_INIT(mod_auth)
PLUGIN_INIT(mod_authn_file)
PLUGIN_INIT(mod_cgi)
PLUGIN_INIT(mod_deflate)
PLUGIN_INIT(mod_dirlisting)
PLUGIN_INIT(mod_extforward)
PLUGIN_INIT(mod_proxy)
PLUGIN_INIT(mod_rrdtool)
PLUGIN_INIT(mod_sockproxy)
PLUGIN_INIT(mod_ssi)
PLUGIN_INIT(mod_status)
PLUGIN_INIT(mod_userdir)
PLUGIN_INIT(mod_vhostdb)
PLUGIN_INIT(mod_webdav)
PLUGIN_INIT(mod_wstunnel)
PLUGIN_INIT(mod_h2)
PLUGIN_INIT(mod_mbedtls)
EOF
cat >> "$SRC/src/CMakeLists.txt" <<'EOF'
if(BUILD_STATIC)
    target_sources(lighttpd PRIVATE mod_mbedtls.c)
    target_link_libraries(lighttpd mod_h2 mbedtls mbedx509 mbedcrypto pthread)
endif()
EOF
(
    cd "$BLD"
    mkdir -p "$BLD/bin"
    cat > "$BLD/bin/pcre2-config" <<EOF
#!/bin/sh
case "\$1" in
    --cflags) echo "-I$SYSROOT/usr/include" ;;
    --libs8|--libs) echo "-L$SYSROOT/usr/lib -lpcre2-8" ;;
    --version) echo "10.44" ;;
esac
EOF
    chmod +x "$BLD/bin/pcre2-config"
    PATH="$BLD/bin:$TC_CROSS:/usr/local/bin:/usr/bin:/bin" \
    cmake "$SRC" \
        -DCMAKE_SYSTEM_NAME=Generic \
        -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
        -DCMAKE_C_COMPILER="$TC_CROSS/x86_64-pc-triesta-gcc" \
        -DCMAKE_AR="$TC_CROSS/x86_64-pc-triesta-ar" \
        -DCMAKE_RANLIB="$TC_CROSS/x86_64-pc-triesta-ranlib" \
        -DCMAKE_SYSROOT="$SYSROOT" \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_FLAGS="-O2 -I$SYSROOT/usr/include -D_GNU_SOURCE" \
        -DCMAKE_EXE_LINKER_FLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib" \
        -DBUILD_STATIC=ON \
        -DWITH_MBEDTLS=ON \
        -DWITH_PCRE2=ON \
        -DWITH_ZLIB=ON \
        -DWITH_ZSTD=ON \
        -DWITH_OPENSSL=OFF \
        -DWITH_BZIP=OFF \
        -DWITH_BROTLI=OFF \
        -DWITH_LUA=OFF \
        -DWITH_LDAP=OFF \
        -DWITH_PAM=OFF \
        -DWITH_MYSQL=OFF \
        -DWITH_PGSQL=OFF \
        -DWITH_DBI=OFF \
        -DWITH_WEBDAV_PROPS=OFF \
        -DWITH_WEBDAV_LOCKS=OFF \
        -DWITH_XATTR=OFF \
        -DZLIB_INCLUDE_DIR="$SYSROOT/usr/include" \
        -DZLIB_LIBRARY="$SYSROOT/usr/lib/libz.a"
    PATH="$BLD/bin:$TC_CROSS:/usr/local/bin:/usr/bin:/bin" make -j"$(nproc)" lighttpd lighttpd-angel
    mkdir -p "$OUT_DIR/usr/sbin"
    cp build/lighttpd build/lighttpd-angel "$OUT_DIR/usr/sbin/"
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/usr/sbin/lighttpd" "$OUT_DIR/usr/sbin/lighttpd-angel" || true
)
rm -rf "$WORK" "$BLD"

## end