#!/bin/sh
## sysroot.sh
## last updated: 27/12/2026
set -eu
sysroot="${SYSROOT:?}"
obj_dir="${OBJ_DIR:-binary_files}"
rm -rf "$sysroot/usr/include" "$sysroot/usr/lib" "$sysroot/lib"
mkdir -p "$sysroot/usr/include/ncursesw" "$sysroot/usr/include/curl" "$sysroot/usr/lib/pkgconfig" "$sysroot/lib" "$sysroot/usr/share/terminfo"
cp -r user/libs/libc/include/* user/libs/libcrypto/include/* "$sysroot/usr/include/"
cp pkgs/argon2id/include/argon2.h pkgs/blake2b/ref/blake2.h pkgs/mbedtls/triesta_mbedtls_config.h \
   pkgs/zlib/zlib.h pkgs/zlib/zconf.h "$sysroot/usr/include/"
cp -r pkgs/mbedtls/include/mbedtls pkgs/mbedtls/include/psa "$sysroot/usr/include/"
cp $CURL_PUB_HDRS "$sysroot/usr/include/curl/"
cp $NCURSES_PUB_HDRS "$sysroot/usr/include/"
cp $NCURSES_PUB_HDRS "$sysroot/usr/include/ncursesw/"
cp "$LIBC_A" "$LIBM_A" "$LIBDL_A" "$LIBPTHREAD_A" "$LIBSSP_A" "$LIBSSP_NS_A" "$LIBNCURSES_A" "$LIBNCURSES_SO" \
   "$LIBPANEL_A" "$LIBPANEL_SO" "$LIBMENU_A" "$LIBMENU_SO" "$LIBFORM_A" "$LIBFORM_SO" \
   $CRT_OBJS "$LIBC_SO" $CRYPTO_PKG_A $CRYPTO_PKG_SO "$LIBCRYPTO_A" "$LIBCRYPTO_SO" \
   "$LIBZ_A" "$LIBZ_SO" "$LIBCURL_A" "$LIBCURL_SO" "$sysroot/usr/lib/"
cp "$LIBPTHREAD_A" "$sysroot/usr/lib/librt.a"
for alias in libncurses libcurses libtinfo; do
    cp "$sysroot/usr/lib/libncursesw.a" "$sysroot/usr/lib/$alias.a"
    [ "$alias" != "libcurses" ] && cp "$sysroot/usr/lib/libncursesw.so" "$sysroot/usr/lib/$alias.so"
done
for sub in panel menu form; do
    cp "$sysroot/usr/lib/lib${sub}w.a" "$sysroot/usr/lib/lib$sub.a"
    cp "$sysroot/usr/lib/lib${sub}w.so" "$sysroot/usr/lib/lib$sub.so"
done
cp "$LIBC_SO" $CRYPTO_PKG_SO "$LIBCRYPTO_SO" "$LIBZ_SO" "$LIBCURL_SO" \
   "$LIBNCURSES_SO" "$LIBPANEL_SO" "$LIBMENU_SO" "$LIBFORM_SO" "$sysroot/lib/"
cp "$sysroot/lib/libncursesw.so" "$sysroot/lib/libncurses.so"
cp "$sysroot/lib/libncursesw.so" "$sysroot/lib/libtinfo.so"
for sub in panel menu form; do
    cp "$sysroot/lib/lib${sub}w.so" "$sysroot/lib/lib$sub.so"
done
cp -a pkgs/ncurses/terminfo/* "$sysroot/usr/share/terminfo/"
for pkg in xz libarchive pkgconf bzip2 zstd libffi expat pcre2 sqlite3 readline lua jq file; do
    pkg_usr="$obj_dir/pkgs/$pkg/usr"
    if [ -d "$pkg_usr/include" ]; then
        cp -a "$pkg_usr/include/"* "$sysroot/usr/include/"
    fi
    if [ -d "$pkg_usr/lib" ]; then
        for f in "$pkg_usr/lib/"*.a; do
            [ -f "$f" ] && cp -a "$f" "$sysroot/usr/lib/"
        done
        if [ -d "$pkg_usr/lib/pkgconfig" ]; then
            cp -a "$pkg_usr/lib/pkgconfig/"*.pc "$sysroot/usr/lib/pkgconfig/" 2>/dev/null || true
        fi
    fi
done

## end