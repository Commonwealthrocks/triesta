#!/bin/sh
## images.sh
## last updated: 27/12/2026
set -eu
mode="${1:?usage: images.sh <ext4|fat32|uefi>}"
obj_dir="${OBJ_DIR:-binary_files}"
rootfs_img="${ROOTFS_IMG:-rootfs.ext4}"
fat32_img="${FAT32_IMG:-fat32.img}"
uefi_img="${UEFI_IMG:-uefi.img}"
mk_rootfs() {
    stg=$(mktemp -d /tmp/triesta_staging.XXXXXX)
    trap 'rm -rf "$stg"' EXIT
    for d in \
        tmp System/Commands System/Process System/Drivers System/Hardware System/Drives System/Server/ssh \
        System/Server/ssh-empty System/IPC System/Runtime System/Configuration System/Fonts System/Help \
        System/Libraries/tin32b/docs System/Libraries/tin32b/include System/Libraries/tin32b/lib System/Libraries/tin32b/src/crt \
        System/Libraries/libc/include System/Libraries/libc/lib \
        System/Libraries/cryptography/include/mbedtls System/Libraries/cryptography/include/psa \
        System/Libraries/cryptography/lib System/Libraries/cryptography/src/argon2id \
        System/Libraries/cryptography/src/blake2b System/Libraries/cryptography/src/mbedtls \
        System/Libraries/cryptography/src/wrapper System/Libraries/zlib/include \
        System/Libraries/zlib/lib System/Libraries/zlib/src \
        System/Libraries/ncurses/include/ncursesw System/Libraries/ncurses/lib \
        System/Libraries/ncurses/terminfo System/Libraries/nano/nano \
        System/Libraries/curl/include/curl System/Libraries/curl/lib \
        System/POSIX/Include/ncursesw System/POSIX/Include/curl \
        System/POSIX/Lib System/POSIX/Target Users/Common/Desktop Users/Guest/Desktop
    do
        mkdir -p "$stg/$d"
    done
    chmod 1777 "$stg/tmp"
    chmod 0755 "$stg/System/Runtime"
    cp -r base_fs/system/configuration/* "$stg/System/Configuration/"
    if [ -d base_fs/system/fonts ]; then
        cp -r base_fs/system/fonts/* "$stg/System/Fonts/"
    fi
    ln -sf /proc/mounts "$stg/System/Configuration/mtab"
    cp -r base_fs/system/help/* "$stg/System/Help/"
    cp -r base_fs/system/tin32b/* "$stg/System/Libraries/tin32b/docs/"
    cp "$obj_dir/asi.elf" "$stg/System/asi.elf"
    cp "$obj_dir/init.elf" "$stg/System/init.elf"
    cp "$obj_dir/shell.elf" "$stg/System/shell.elf"
    cp "$obj_dir/shell.elf" "$stg/System/Commands/sh"
    cp "$obj_dir/telnetd.elf" "$stg/System/Server/telnetd.elf"
    cp $OPENSSH_SERVER_ELFS "$stg/System/Server/"
    cp base_fs/system/server/ssh/* "$stg/System/Server/ssh/"
    cp "$SSH_HOST_ED25519" "$SSH_HOST_ED25519.pub" "$SSH_HOST_ECDSA" "$SSH_HOST_ECDSA.pub" "$stg/System/Server/ssh/"
    for f in $CMD_ELFS "$NANO_ELF" "$CURL_ELF" $OPENSSH_CLIENT_ELFS; do
        [ -f "$f" ] || continue
        bn=$(basename "$f" .elf)
        cp "$f" "$stg/System/Commands/$bn"
    done
    if [ -f "$stg/System/Commands/test" ]; then
        ln -f "$stg/System/Commands/test" "$stg/System/Commands/["
    fi
    if [ -f "$stg/System/Commands/cls" ]; then
        ln -f "$stg/System/Commands/cls" "$stg/System/Commands/clear"
    fi
    cp pkgs/nano/syntax/*.nanorc "$stg/System/Libraries/nano/nano/"
    cp -r user/libs/libc/include/* "$stg/System/Libraries/libc/include/"
    cp -r user/libs/libtin32b/include/* "$stg/System/Libraries/tin32b/include/"
    cp -r user/libs/libtin32b/src/* "$stg/System/Libraries/tin32b/src/"
    cp -r user/libs/libtin32b/crt/* "$stg/System/Libraries/tin32b/src/crt/"
    cp user/libs/libtin32b/tin.ld mk/tin_gcc.sh "$stg/System/Libraries/tin32b/lib/"
    cp "$obj_dir/tin_crt0.o" "$LIBTIN32B_A" "$stg/System/Libraries/tin32b/lib/"
    chmod +x "$stg/System/Libraries/tin32b/lib/tin_gcc.sh"
    cp -alf "$stg/System/Libraries/tin32b/include/"* "$stg/System/Libraries/libc/include/"
    ln -f "$stg/System/Libraries/tin32b/lib/tin_crt0.o" "$stg/System/Libraries/libc/lib/tin_crt0.o"
    ln -f "$stg/System/Libraries/tin32b/lib/libtin32b.a" "$stg/System/Libraries/libc/lib/libtin32b.a"
    cp "$LIBC_SO" "$LIBC_A" "$LIBM_A" "$LIBDL_A" "$LIBPTHREAD_A" "$LIBSSP_A" "$LIBSSP_NS_A" \
       "$obj_dir/libc/crt0.o" "$obj_dir/libc/crti.o" "$obj_dir/libc/crtn.o" \
       "$stg/System/Libraries/libc/lib/"
    ln -f "$stg/System/Libraries/libc/lib/libc.so" "$stg/System/Libraries/libc.so"
    cp -alf "$stg/System/Libraries/libc/include/"* "$stg/System/POSIX/Include/"
    cp -alf "$stg/System/Libraries/libc/lib/"* "$stg/System/POSIX/Lib/"
    cp $NCURSES_PUB_HDRS "$stg/System/Libraries/ncurses/include/"
    for h in $NCURSES_PUB_HDRS; do
        bn=$(basename "$h")
        ln -f "$stg/System/Libraries/ncurses/include/$bn" "$stg/System/Libraries/ncurses/include/ncursesw/$bn"
        ln -f "$stg/System/Libraries/ncurses/include/$bn" "$stg/System/POSIX/Include/$bn"
        ln -f "$stg/System/Libraries/ncurses/include/$bn" "$stg/System/POSIX/Include/ncursesw/$bn"
    done
    cp "$LIBNCURSES_A" "$LIBNCURSES_SO" "$LIBPANEL_A" "$LIBPANEL_SO" \
       "$LIBMENU_A" "$LIBMENU_SO" "$LIBFORM_A" "$LIBFORM_SO" "$stg/System/Libraries/ncurses/lib/"
    for alias in libncurses libcurses libtinfo; do
        ln -f "$stg/System/Libraries/ncurses/lib/libncursesw.a" "$stg/System/Libraries/ncurses/lib/$alias.a"
        [ "$alias" != "libcurses" ] && ln -f "$stg/System/Libraries/ncurses/lib/libncursesw.so" "$stg/System/Libraries/ncurses/lib/$alias.so"
    done
    for sub in panel menu form; do
        ln -f "$stg/System/Libraries/ncurses/lib/lib${sub}w.a" "$stg/System/Libraries/ncurses/lib/lib$sub.a"
        ln -f "$stg/System/Libraries/ncurses/lib/lib${sub}w.so" "$stg/System/Libraries/ncurses/lib/lib$sub.so"
    done
    cp -a pkgs/ncurses/terminfo/* "$stg/System/Libraries/ncurses/terminfo/"
    cp -alf "$stg/System/Libraries/ncurses/lib/"* "$stg/System/POSIX/Lib/"
    cp "$LIBCRYPTO_A" "$LIBCRYPTO_SO" $CRYPTO_PKG_A $CRYPTO_PKG_SO "$stg/System/Libraries/cryptography/lib/"
    for so in libcrypto.so libargon2id.so libblake2b.so libmbedcrypto.so libmbedx509.so libmbedtls.so; do
        ln -f "$stg/System/Libraries/cryptography/lib/$so" "$stg/System/Libraries/$so"
    done
    cp -r user/libs/libcrypto/include/* "$stg/System/Libraries/cryptography/include/"
    cp pkgs/argon2id/include/argon2.h pkgs/blake2b/ref/blake2.h pkgs/mbedtls/triesta_mbedtls_config.h \
       "$stg/System/Libraries/cryptography/include/"
    cp -r pkgs/mbedtls/include/mbedtls/* "$stg/System/Libraries/cryptography/include/mbedtls/"
    cp -r pkgs/mbedtls/include/psa/* "$stg/System/Libraries/cryptography/include/psa/"
    cp -r user/libs/libcrypto/src/* "$stg/System/Libraries/cryptography/src/wrapper/"
    cp -r pkgs/argon2id/src/* "$stg/System/Libraries/cryptography/src/argon2id/"
    cp -r pkgs/blake2b/ref/* "$stg/System/Libraries/cryptography/src/blake2b/"
    cp -r pkgs/mbedtls/library/* "$stg/System/Libraries/cryptography/src/mbedtls/"
    cp -alf "$stg/System/Libraries/cryptography/include/"* "$stg/System/POSIX/Include/"
    cp -alf "$stg/System/Libraries/cryptography/lib/"* "$stg/System/POSIX/Lib/"
    cp pkgs/zlib/zlib.h pkgs/zlib/zconf.h "$stg/System/Libraries/zlib/include/"
    cp "$LIBZ_A" "$LIBZ_SO" "$stg/System/Libraries/zlib/lib/"
    cp -a pkgs/zlib/* "$stg/System/Libraries/zlib/src/"
    ln -f "$stg/System/Libraries/zlib/lib/libz.so" "$stg/System/Libraries/libz.so"
    cp -alf "$stg/System/Libraries/zlib/include/"* "$stg/System/POSIX/Include/"
    cp -alf "$stg/System/Libraries/zlib/lib/"* "$stg/System/POSIX/Lib/"
    cp $CURL_PUB_HDRS "$stg/System/Libraries/curl/include/curl/"
    cp "$LIBCURL_A" "$LIBCURL_SO" "$stg/System/Libraries/curl/lib/"
    ln -f "$stg/System/Libraries/curl/lib/libcurl.so" "$stg/System/Libraries/libcurl.so"
    cp -alf "$stg/System/Libraries/curl/include/curl/"* "$stg/System/POSIX/Include/curl/"
    cp -alf "$stg/System/Libraries/curl/lib/"* "$stg/System/POSIX/Lib/"
    if [ -f "$OBJ_DIR/pkgs/make/usr/bin/make" ]; then
        cp "$OBJ_DIR/pkgs/make/usr/bin/make" "$stg/System/Commands/make"
    elif [ -f "$HOME/triesta-toolchain/build/make/make" ]; then
        cp "$HOME/triesta-toolchain/build/make/make" "$stg/System/Commands/make"
    fi
    xz_pkg="$OBJ_DIR/pkgs/xz/usr"
    if [ -d "$xz_pkg/bin" ]; then
        cp "$xz_pkg/bin/xz" "$stg/System/Commands/xz"
        ln -f "$stg/System/Commands/xz" "$stg/System/Commands/unxz"
        ln -f "$stg/System/Commands/xz" "$stg/System/Commands/xzcat"
        ln -f "$stg/System/Commands/xz" "$stg/System/Commands/lzma"
        mkdir -p "$stg/System/Libraries/xz/include" "$stg/System/Libraries/xz/lib"
        cp -a "$xz_pkg/include/"* "$stg/System/Libraries/xz/include/"
        cp -a "$xz_pkg/lib/liblzma.a" "$stg/System/Libraries/xz/lib/"
        cp -alf "$stg/System/Libraries/xz/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/xz/lib/"* "$stg/System/POSIX/Lib/"
    fi
    arc_pkg="$OBJ_DIR/pkgs/libarchive/usr"
    if [ -d "$arc_pkg/bin" ]; then
        cp "$arc_pkg/bin/bsdtar" "$stg/System/Commands/bsdtar"
        ln -f "$stg/System/Commands/bsdtar" "$stg/System/Commands/tar"
        cp "$arc_pkg/bin/bsdcpio" "$stg/System/Commands/bsdcpio"
        mkdir -p "$stg/System/Libraries/libarchive/include" "$stg/System/Libraries/libarchive/lib"
        cp -a "$arc_pkg/include/"* "$stg/System/Libraries/libarchive/include/"
        cp -a "$arc_pkg/lib/libarchive.a" "$stg/System/Libraries/libarchive/lib/"
        cp -alf "$stg/System/Libraries/libarchive/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/libarchive/lib/"* "$stg/System/POSIX/Lib/"
    fi
    gz_pkg="$OBJ_DIR/pkgs/gzip/usr"
    if [ -f "$gz_pkg/bin/gzip" ]; then
        cp "$gz_pkg/bin/gzip" "$stg/System/Commands/gzip"
        ln -f "$stg/System/Commands/gzip" "$stg/System/Commands/gunzip"
        ln -f "$stg/System/Commands/gzip" "$stg/System/Commands/zcat"
        ln -f "$stg/System/Commands/gzip" "$stg/System/Commands/uncompress"
    fi
    ninja_pkg="$OBJ_DIR/pkgs/ninja/usr"
    if [ -f "$ninja_pkg/bin/ninja" ]; then
        cp "$ninja_pkg/bin/ninja" "$stg/System/Commands/ninja"
    fi
    le_pkg="$OBJ_DIR/pkgs/libevent/usr"
    if [ -f "$le_pkg/lib/libevent_core.a" ]; then
        mkdir -p "$stg/System/Libraries/libevent/include" "$stg/System/Libraries/libevent/lib"
        cp -a "$le_pkg/include/"* "$stg/System/Libraries/libevent/include/"
        cp -a "$le_pkg/lib/"libevent*.a "$stg/System/Libraries/libevent/lib/"
        cp -alf "$stg/System/Libraries/libevent/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/libevent/lib/"* "$stg/System/POSIX/Lib/"
    fi
    tmux_pkg="$OBJ_DIR/pkgs/tmux/usr"
    if [ -f "$tmux_pkg/bin/tmux" ]; then
        cp "$tmux_pkg/bin/tmux" "$stg/System/Commands/tmux"
    fi
    perl_pkg="$OBJ_DIR/pkgs/perl/usr"
    if [ -f "$perl_pkg/bin/perl" ]; then
        mkdir -p "$stg/System/Libraries/perl/lib"
        cp "$perl_pkg/bin/perl" "$stg/System/Commands/perl"
        for pscript in prove pod2man pod2text pod2usage xsubpp shasum json_pp; do
            if [ -f "$perl_pkg/bin/$pscript" ]; then
                cp "$perl_pkg/bin/$pscript" "$stg/System/Commands/$pscript"
            fi
        done
        if [ -d "$perl_pkg/lib/perl5" ]; then
            cp -a "$perl_pkg/lib/perl5" "$stg/System/Libraries/perl/lib/"
            cp -alf "$stg/System/Libraries/perl/lib/perl5" "$stg/System/POSIX/Lib/"
        fi
    fi
    git_pkg="$OBJ_DIR/pkgs/git/usr"
    if [ -f "$git_pkg/bin/git" ]; then
        mkdir -p "$stg/System/Libraries/git" "$stg/System/POSIX/Libexec" "$stg/System/POSIX/Share"
        cp -a "$git_pkg/"* "$stg/System/Libraries/git/"
        cp -alf "$stg/System/Libraries/git/bin/"* "$stg/System/Commands/"
        if [ -d "$stg/System/Libraries/git/libexec/git-core" ]; then
            cp -alf "$stg/System/Libraries/git/libexec/git-core" "$stg/System/POSIX/Libexec/"
        fi
        if [ -d "$stg/System/Libraries/git/share" ]; then
            cp -alf "$stg/System/Libraries/git/share/"* "$stg/System/POSIX/Share/"
        fi
    fi
    nasm_pkg="$OBJ_DIR/pkgs/nasm/usr"
    if [ -f "$nasm_pkg/bin/nasm" ]; then
        cp "$nasm_pkg/bin/nasm" "$stg/System/Commands/nasm"
        [ -f "$nasm_pkg/bin/ndisasm" ] && cp "$nasm_pkg/bin/ndisasm" "$stg/System/Commands/ndisasm"
    fi
    dash_pkg="$OBJ_DIR/pkgs/dash/usr"
    if [ -f "$dash_pkg/bin/dash" ]; then
        cp "$dash_pkg/bin/dash" "$stg/System/Commands/dash"
        ln -f "$stg/System/Commands/dash" "$stg/System/Commands/sh"
    fi
    m4_pkg="$OBJ_DIR/pkgs/m4/usr"
    if [ -f "$m4_pkg/bin/m4" ]; then
        cp "$m4_pkg/bin/m4" "$stg/System/Commands/m4"
    fi
    ac_pkg="$OBJ_DIR/pkgs/autoconf/usr"
    if [ -d "$ac_pkg/bin" ]; then
        mkdir -p "$stg/System/Libraries/autoconf/share" "$stg/System/POSIX/Share"
        for tool in autoconf autoheader autom4te autoreconf autoscan autoupdate ifnames; do
            [ -f "$ac_pkg/bin/$tool" ] && cp "$ac_pkg/bin/$tool" "$stg/System/Commands/$tool"
        done
        if [ -d "$ac_pkg/share/autoconf" ]; then
            cp -a "$ac_pkg/share/autoconf" "$stg/System/Libraries/autoconf/share/"
            cp -alf "$stg/System/Libraries/autoconf/share/autoconf" "$stg/System/POSIX/Share/"
        fi
    fi
    am_pkg="$OBJ_DIR/pkgs/automake/usr"
    if [ -d "$am_pkg/bin" ]; then
        mkdir -p "$stg/System/Libraries/automake/share" "$stg/System/POSIX/Share"
        for tool in automake automake-1.17 aclocal aclocal-1.17; do
            [ -f "$am_pkg/bin/$tool" ] && cp "$am_pkg/bin/$tool" "$stg/System/Commands/$tool"
        done
        for d in aclocal aclocal-1.17 automake-1.17; do
            if [ -d "$am_pkg/share/$d" ]; then
                cp -a "$am_pkg/share/$d" "$stg/System/Libraries/automake/share/"
                mkdir -p "$stg/System/POSIX/Share/$d"
                cp -alf "$stg/System/Libraries/automake/share/$d/"* "$stg/System/POSIX/Share/$d/"
            fi
        done
    fi
    pc_pkg="$OBJ_DIR/pkgs/pkgconf/usr"
    if [ -f "$pc_pkg/bin/pkgconf" ]; then
        cp "$pc_pkg/bin/pkgconf" "$stg/System/Commands/pkgconf"
        ln -f "$stg/System/Commands/pkgconf" "$stg/System/Commands/pkg-config"
        [ -f "$pc_pkg/bin/bomtool" ] && cp "$pc_pkg/bin/bomtool" "$stg/System/Commands/bomtool"
        mkdir -p "$stg/System/Libraries/pkgconf/include" "$stg/System/Libraries/pkgconf/lib" "$stg/System/POSIX/Share/aclocal" "$stg/System/POSIX/Lib/pkgconfig"
        [ -d "$pc_pkg/include/pkgconf" ] && cp -a "$pc_pkg/include/pkgconf" "$stg/System/Libraries/pkgconf/include/"
        [ -f "$pc_pkg/lib/libpkgconf.a" ] && cp -a "$pc_pkg/lib/libpkgconf.a" "$stg/System/Libraries/pkgconf/lib/"
        [ -d "$stg/System/Libraries/pkgconf/include/pkgconf" ] && cp -alf "$stg/System/Libraries/pkgconf/include/pkgconf" "$stg/System/POSIX/Include/"
        [ -f "$stg/System/Libraries/pkgconf/lib/libpkgconf.a" ] && cp -alf "$stg/System/Libraries/pkgconf/lib/libpkgconf.a" "$stg/System/POSIX/Lib/"
        [ -f "$pc_pkg/lib/pkgconfig/libpkgconf.pc" ] && cp -a "$pc_pkg/lib/pkgconfig/libpkgconf.pc" "$stg/System/POSIX/Lib/pkgconfig/"
        [ -f "$pc_pkg/share/aclocal/pkg.m4" ] && cp -a "$pc_pkg/share/aclocal/pkg.m4" "$stg/System/POSIX/Share/aclocal/"
    fi
    patch_pkg="$OBJ_DIR/pkgs/patch/usr"
    if [ -f "$patch_pkg/bin/patch" ]; then
        cp "$patch_pkg/bin/patch" "$stg/System/Commands/patch"
    fi
    bison_pkg="$OBJ_DIR/pkgs/bison/usr"
    if [ -f "$bison_pkg/bin/bison" ]; then
        cp "$bison_pkg/bin/bison" "$stg/System/Commands/bison"
        [ -f "$bison_pkg/bin/yacc" ] && cp "$bison_pkg/bin/yacc" "$stg/System/Commands/yacc"
        mkdir -p "$stg/System/Libraries/bison/lib" "$stg/System/Libraries/bison/share" "$stg/System/POSIX/Share/aclocal"
        [ -f "$bison_pkg/lib/liby.a" ] && cp -a "$bison_pkg/lib/liby.a" "$stg/System/Libraries/bison/lib/" && cp -alf "$stg/System/Libraries/bison/lib/liby.a" "$stg/System/POSIX/Lib/"
        if [ -d "$bison_pkg/share/bison" ]; then
            cp -a "$bison_pkg/share/bison" "$stg/System/Libraries/bison/share/"
            cp -alf "$stg/System/Libraries/bison/share/bison" "$stg/System/POSIX/Share/"
        fi
        [ -f "$bison_pkg/share/aclocal/bison-i18n.m4" ] && cp -a "$bison_pkg/share/aclocal/bison-i18n.m4" "$stg/System/POSIX/Share/aclocal/"
    fi
    flex_pkg="$OBJ_DIR/pkgs/flex/usr"
    if [ -f "$flex_pkg/bin/flex" ]; then
        cp "$flex_pkg/bin/flex" "$stg/System/Commands/flex"
        ln -f "$stg/System/Commands/flex" "$stg/System/Commands/lex"
        ln -f "$stg/System/Commands/flex" "$stg/System/Commands/flex++"
        mkdir -p "$stg/System/Libraries/flex/include" "$stg/System/Libraries/flex/lib"
        [ -f "$flex_pkg/include/FlexLexer.h" ] && cp -a "$flex_pkg/include/FlexLexer.h" "$stg/System/Libraries/flex/include/" && cp -alf "$stg/System/Libraries/flex/include/FlexLexer.h" "$stg/System/POSIX/Include/"
        [ -f "$flex_pkg/lib/libfl.a" ] && cp -a "$flex_pkg/lib/libfl.a" "$stg/System/Libraries/flex/lib/" && cp -alf "$stg/System/Libraries/flex/lib/libfl.a" "$stg/System/POSIX/Lib/"
    fi
    bz2_pkg="$OBJ_DIR/pkgs/bzip2/usr"
    if [ -f "$bz2_pkg/bin/bzip2" ]; then
        cp "$bz2_pkg/bin/bzip2" "$stg/System/Commands/bzip2"
        ln -f "$stg/System/Commands/bzip2" "$stg/System/Commands/bunzip2"
        ln -f "$stg/System/Commands/bzip2" "$stg/System/Commands/bzcat"
        [ -f "$bz2_pkg/bin/bzip2recover" ] && cp "$bz2_pkg/bin/bzip2recover" "$stg/System/Commands/bzip2recover"
        mkdir -p "$stg/System/Libraries/bzip2/include" "$stg/System/Libraries/bzip2/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$bz2_pkg/include/bzlib.h" "$stg/System/Libraries/bzip2/include/"
        cp -a "$bz2_pkg/lib/libbz2.a" "$stg/System/Libraries/bzip2/lib/"
        cp -alf "$stg/System/Libraries/bzip2/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/bzip2/lib/"* "$stg/System/POSIX/Lib/"
        [ -f "$bz2_pkg/lib/pkgconfig/bzip2.pc" ] && cp -a "$bz2_pkg/lib/pkgconfig/bzip2.pc" "$stg/System/POSIX/Lib/pkgconfig/"
    fi
    zstd_pkg="$OBJ_DIR/pkgs/zstd/usr"
    if [ -f "$zstd_pkg/bin/zstd" ]; then
        cp "$zstd_pkg/bin/zstd" "$stg/System/Commands/zstd"
        ln -f "$stg/System/Commands/zstd" "$stg/System/Commands/unzstd"
        ln -f "$stg/System/Commands/zstd" "$stg/System/Commands/zstdcat"
        mkdir -p "$stg/System/Libraries/zstd/include" "$stg/System/Libraries/zstd/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$zstd_pkg/include/"*.h "$stg/System/Libraries/zstd/include/"
        cp -a "$zstd_pkg/lib/libzstd.a" "$stg/System/Libraries/zstd/lib/"
        cp -alf "$stg/System/Libraries/zstd/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/zstd/lib/"* "$stg/System/POSIX/Lib/"
        [ -f "$zstd_pkg/lib/pkgconfig/libzstd.pc" ] && cp -a "$zstd_pkg/lib/pkgconfig/libzstd.pc" "$stg/System/POSIX/Lib/pkgconfig/"
    fi
    ffi_pkg="$OBJ_DIR/pkgs/libffi/usr"
    if [ -f "$ffi_pkg/lib/libffi.a" ]; then
        mkdir -p "$stg/System/Libraries/libffi/include" "$stg/System/Libraries/libffi/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$ffi_pkg/include/"*.h "$stg/System/Libraries/libffi/include/"
        cp -a "$ffi_pkg/lib/libffi.a" "$stg/System/Libraries/libffi/lib/"
        cp -alf "$stg/System/Libraries/libffi/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/libffi/lib/"* "$stg/System/POSIX/Lib/"
        [ -f "$ffi_pkg/lib/pkgconfig/libffi.pc" ] && cp -a "$ffi_pkg/lib/pkgconfig/libffi.pc" "$stg/System/POSIX/Lib/pkgconfig/"
    fi
    expat_pkg="$OBJ_DIR/pkgs/expat/usr"
    if [ -f "$expat_pkg/lib/libexpat.a" ]; then
        [ -f "$expat_pkg/bin/xmlwf" ] && cp "$expat_pkg/bin/xmlwf" "$stg/System/Commands/xmlwf"
        mkdir -p "$stg/System/Libraries/expat/include" "$stg/System/Libraries/expat/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$expat_pkg/include/"*.h "$stg/System/Libraries/expat/include/"
        cp -a "$expat_pkg/lib/libexpat.a" "$stg/System/Libraries/expat/lib/"
        cp -alf "$stg/System/Libraries/expat/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/expat/lib/"* "$stg/System/POSIX/Lib/"
        [ -f "$expat_pkg/lib/pkgconfig/expat.pc" ] && cp -a "$expat_pkg/lib/pkgconfig/expat.pc" "$stg/System/POSIX/Lib/pkgconfig/"
    fi
    pcre2_pkg="$OBJ_DIR/pkgs/pcre2/usr"
    if [ -f "$pcre2_pkg/lib/libpcre2-8.a" ]; then
        for cli in pcre2grep pcre2test pcre2-config; do
            [ -f "$pcre2_pkg/bin/$cli" ] && cp "$pcre2_pkg/bin/$cli" "$stg/System/Commands/$cli"
        done
        mkdir -p "$stg/System/Libraries/pcre2/include" "$stg/System/Libraries/pcre2/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$pcre2_pkg/include/"*.h "$stg/System/Libraries/pcre2/include/"
        cp -a "$pcre2_pkg/lib/"libpcre2*.a "$stg/System/Libraries/pcre2/lib/"
        cp -alf "$stg/System/Libraries/pcre2/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/pcre2/lib/"* "$stg/System/POSIX/Lib/"
        cp -a "$pcre2_pkg/lib/pkgconfig/"*.pc "$stg/System/POSIX/Lib/pkgconfig/" 2>/dev/null || true
    fi
    sql_pkg="$OBJ_DIR/pkgs/sqlite3/usr"
    if [ -f "$sql_pkg/lib/libsqlite3.a" ]; then
        [ -f "$sql_pkg/bin/sqlite3" ] && cp "$sql_pkg/bin/sqlite3" "$stg/System/Commands/sqlite3"
        mkdir -p "$stg/System/Libraries/sqlite3/include" "$stg/System/Libraries/sqlite3/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$sql_pkg/include/"*.h "$stg/System/Libraries/sqlite3/include/"
        cp -a "$sql_pkg/lib/libsqlite3.a" "$stg/System/Libraries/sqlite3/lib/"
        cp -alf "$stg/System/Libraries/sqlite3/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/sqlite3/lib/"* "$stg/System/POSIX/Lib/"
        [ -f "$sql_pkg/lib/pkgconfig/sqlite3.pc" ] && cp -a "$sql_pkg/lib/pkgconfig/sqlite3.pc" "$stg/System/POSIX/Lib/pkgconfig/"
    fi
    rl_pkg="$OBJ_DIR/pkgs/readline/usr"
    if [ -f "$rl_pkg/lib/libreadline.a" ]; then
        mkdir -p "$stg/System/Libraries/readline/include" "$stg/System/Libraries/readline/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$rl_pkg/include/"* "$stg/System/Libraries/readline/include/"
        cp -a "$rl_pkg/lib/"lib*.a "$stg/System/Libraries/readline/lib/"
        cp -alf "$stg/System/Libraries/readline/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/readline/lib/"* "$stg/System/POSIX/Lib/"
        [ -f "$rl_pkg/lib/pkgconfig/readline.pc" ] && cp -a "$rl_pkg/lib/pkgconfig/readline.pc" "$stg/System/POSIX/Lib/pkgconfig/"
    fi
    lua_pkg="$OBJ_DIR/pkgs/lua/usr"
    if [ -f "$lua_pkg/bin/lua" ]; then
        cp "$lua_pkg/bin/lua" "$stg/System/Commands/lua"
        [ -f "$lua_pkg/bin/luac" ] && cp "$lua_pkg/bin/luac" "$stg/System/Commands/luac"
        mkdir -p "$stg/System/Libraries/lua/include" "$stg/System/Libraries/lua/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$lua_pkg/include/"* "$stg/System/Libraries/lua/include/"
        [ -f "$lua_pkg/lib/liblua.a" ] && cp -a "$lua_pkg/lib/liblua.a" "$stg/System/Libraries/lua/lib/"
        cp -alf "$stg/System/Libraries/lua/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/lua/lib/"* "$stg/System/POSIX/Lib/"
        [ -f "$lua_pkg/lib/pkgconfig/lua.pc" ] && cp -a "$lua_pkg/lib/pkgconfig/lua.pc" "$stg/System/POSIX/Lib/pkgconfig/"
    fi
    py_pkg="$OBJ_DIR/pkgs/python/usr"
    if [ -f "$py_pkg/bin/python3.13" ]; then
        cp "$py_pkg/bin/python3.13" "$stg/System/Commands/python3.13"
        ln -f "$stg/System/Commands/python3.13" "$stg/System/Commands/python3"
        ln -f "$stg/System/Commands/python3.13" "$stg/System/Commands/python"
        [ -f "$py_pkg/bin/python3.13-config" ] && cp "$py_pkg/bin/python3.13-config" "$stg/System/Commands/python3.13-config" && ln -f "$stg/System/Commands/python3.13-config" "$stg/System/Commands/python3-config"
        mkdir -p "$stg/System/Libraries/python/include" "$stg/System/Libraries/python/lib" "$stg/System/POSIX/Lib/pkgconfig"
        if [ -d "$py_pkg/include/python3.13" ]; then
            cp -a "$py_pkg/include/python3.13" "$stg/System/Libraries/python/include/"
            cp -alf "$stg/System/Libraries/python/include/python3.13" "$stg/System/POSIX/Include/"
        fi
        if [ -d "$py_pkg/lib/python3.13" ]; then
            cp -a "$py_pkg/lib/python3.13" "$stg/System/Libraries/python/lib/"
            cp -alf "$stg/System/Libraries/python/lib/python3.13" "$stg/System/POSIX/Lib/"
        fi
        if [ -d "$py_pkg/lib/pkgconfig" ]; then
            cp -a "$py_pkg/lib/pkgconfig/"*.pc "$stg/System/POSIX/Lib/pkgconfig/" 2>/dev/null || true
        fi
    fi
    less_pkg="$OBJ_DIR/pkgs/less/usr"
    if [ -f "$less_pkg/bin/less" ]; then
        cp "$less_pkg/bin/less" "$stg/System/Commands/less"
        [ -f "$less_pkg/bin/lessecho" ] && cp "$less_pkg/bin/lessecho" "$stg/System/Commands/lessecho"
        [ -f "$less_pkg/bin/lesskey" ] && cp "$less_pkg/bin/lesskey" "$stg/System/Commands/lesskey"
    fi
    bc_pkg="$OBJ_DIR/pkgs/bc/usr"
    if [ -f "$bc_pkg/bin/bc" ]; then
        cp "$bc_pkg/bin/bc" "$stg/System/Commands/bc"
        [ -f "$bc_pkg/bin/dc" ] && cp "$bc_pkg/bin/dc" "$stg/System/Commands/dc"
    fi
    jq_pkg="$OBJ_DIR/pkgs/jq/usr"
    if [ -f "$jq_pkg/bin/jq" ]; then
        cp "$jq_pkg/bin/jq" "$stg/System/Commands/jq"
        mkdir -p "$stg/System/Libraries/jq/include" "$stg/System/Libraries/jq/lib" "$stg/System/POSIX/Lib/pkgconfig"
        cp -a "$jq_pkg/include/"*.h "$stg/System/Libraries/jq/include/"
        cp -a "$jq_pkg/lib/"lib*.a "$stg/System/Libraries/jq/lib/"
        cp -alf "$stg/System/Libraries/jq/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/jq/lib/"* "$stg/System/POSIX/Lib/"
        cp -a "$jq_pkg/lib/pkgconfig/"*.pc "$stg/System/POSIX/Lib/pkgconfig/" 2>/dev/null || true
    fi
    file_pkg="$OBJ_DIR/pkgs/file/usr"
    if [ -f "$file_pkg/bin/file" ]; then
        cp "$file_pkg/bin/file" "$stg/System/Commands/file"
        mkdir -p "$stg/System/Libraries/file/include" "$stg/System/Libraries/file/lib" "$stg/System/Libraries/file/share" "$stg/System/POSIX/Lib/pkgconfig" "$stg/System/POSIX/Share"
        [ -f "$file_pkg/include/magic.h" ] && cp -a "$file_pkg/include/magic.h" "$stg/System/Libraries/file/include/" && cp -alf "$stg/System/Libraries/file/include/magic.h" "$stg/System/POSIX/Include/"
        [ -f "$file_pkg/lib/libmagic.a" ] && cp -a "$file_pkg/lib/libmagic.a" "$stg/System/Libraries/file/lib/" && cp -alf "$stg/System/Libraries/file/lib/libmagic.a" "$stg/System/POSIX/Lib/"
        [ -f "$file_pkg/lib/pkgconfig/libmagic.pc" ] && cp -a "$file_pkg/lib/pkgconfig/libmagic.pc" "$stg/System/POSIX/Lib/pkgconfig/"
        if [ -d "$file_pkg/share/misc" ]; then
            cp -a "$file_pkg/share/misc" "$stg/System/Libraries/file/share/"
            mkdir -p "$stg/System/POSIX/Share/misc"
            cp -alf "$stg/System/Libraries/file/share/misc/"* "$stg/System/POSIX/Share/misc/"
        fi
    fi
    vim_pkg="$OBJ_DIR/pkgs/vim/usr"
    if [ -f "$vim_pkg/bin/vim" ]; then
        cp "$vim_pkg/bin/vim" "$stg/System/Commands/vim"
        ln -f "$stg/System/Commands/vim" "$stg/System/Commands/vi"
        ln -f "$stg/System/Commands/vim" "$stg/System/Commands/view"
        ln -f "$stg/System/Commands/vim" "$stg/System/Commands/ex"
        [ -f "$vim_pkg/bin/xxd" ] && cp "$vim_pkg/bin/xxd" "$stg/System/Commands/xxd"
        if [ -d "$vim_pkg/share/vim" ]; then
            mkdir -p "$stg/System/Libraries/vim/share" "$stg/System/POSIX/Share"
            cp -a "$vim_pkg/share/vim" "$stg/System/Libraries/vim/share/"
            cp -alf "$stg/System/Libraries/vim/share/vim" "$stg/System/POSIX/Share/"
        fi
    fi
    rsync_pkg="$OBJ_DIR/pkgs/rsync/usr"
    if [ -f "$rsync_pkg/bin/rsync" ]; then
        cp "$rsync_pkg/bin/rsync" "$stg/System/Commands/rsync"
    fi
    socat_pkg="$OBJ_DIR/pkgs/socat/usr"
    if [ -f "$socat_pkg/bin/socat" ]; then
        cp "$socat_pkg/bin/socat" "$stg/System/Commands/socat"
        [ -f "$socat_pkg/bin/procan" ] && cp "$socat_pkg/bin/procan" "$stg/System/Commands/procan"
        [ -f "$socat_pkg/bin/filan" ] && cp "$socat_pkg/bin/filan" "$stg/System/Commands/filan"
    fi
    iperf3_pkg="$OBJ_DIR/pkgs/iperf3/usr"
    if [ -f "$iperf3_pkg/bin/iperf3" ]; then
        cp "$iperf3_pkg/bin/iperf3" "$stg/System/Commands/iperf3"
        if [ -f "$iperf3_pkg/lib/libiperf.a" ]; then
            mkdir -p "$stg/System/Libraries/iperf3/include" "$stg/System/Libraries/iperf3/lib"
            cp -a "$iperf3_pkg/include/"*.h "$stg/System/Libraries/iperf3/include/"
            cp -a "$iperf3_pkg/lib/libiperf.a" "$stg/System/Libraries/iperf3/lib/"
            cp -alf "$stg/System/Libraries/iperf3/include/"* "$stg/System/POSIX/Include/"
            cp -alf "$stg/System/Libraries/iperf3/lib/libiperf.a" "$stg/System/POSIX/Lib/"
        fi
    fi
    lighttpd_pkg="$OBJ_DIR/pkgs/lighttpd/usr"
    if [ -f "$lighttpd_pkg/sbin/lighttpd" ]; then
        cp "$lighttpd_pkg/sbin/lighttpd" "$stg/System/Commands/lighttpd"
        [ -f "$lighttpd_pkg/sbin/lighttpd-angel" ] && cp "$lighttpd_pkg/sbin/lighttpd-angel" "$stg/System/Commands/lighttpd-angel"
    fi
    valkey_pkg="$OBJ_DIR/pkgs/valkey/usr"
    if [ -f "$valkey_pkg/bin/valkey-server" ]; then
        cp "$valkey_pkg/bin/valkey-server" "$stg/System/Commands/valkey-server"
        [ -f "$valkey_pkg/bin/valkey-cli" ] && cp "$valkey_pkg/bin/valkey-cli" "$stg/System/Commands/valkey-cli"
        [ -f "$valkey_pkg/bin/valkey-benchmark" ] && cp "$valkey_pkg/bin/valkey-benchmark" "$stg/System/Commands/valkey-benchmark"
    fi
    cmake_pkg="$OBJ_DIR/pkgs/cmake/usr"
    if [ -d "$cmake_pkg/bin" ]; then
        mkdir -p "$stg/System/Libraries/cmake/bin" "$stg/System/Libraries/cmake/share" "$stg/System/POSIX/Share"
        for bin in cmake ctest cpack; do
            if [ -f "$cmake_pkg/bin/$bin" ]; then
                cp "$cmake_pkg/bin/$bin" "$stg/System/Libraries/cmake/bin/$bin"
                ln -f "$stg/System/Libraries/cmake/bin/$bin" "$stg/System/Commands/$bin"
            fi
        done
        if [ -d "$cmake_pkg/share" ]; then
            cp -a "$cmake_pkg/share/"* "$stg/System/Libraries/cmake/share/"
            cp -alf "$stg/System/Libraries/cmake/share/"* "$stg/System/POSIX/Share/"
        fi
    fi
    binutils_pkg="$OBJ_DIR/pkgs/gnu_binutils/usr"
    gcc_pkg="$OBJ_DIR/pkgs/gcc/usr"
    if [ -d "$binutils_pkg/bin" ]; then
        mkdir -p "$stg/System/Libraries/gnu_binutils/bin" "$stg/System/Libraries/gnu_binutils/target" "$stg/System/Libraries/gcc/target"
        cp -a "$binutils_pkg/bin/"* "$stg/System/Libraries/gnu_binutils/bin/"
        if [ -f "$stg/System/Libraries/gnu_binutils/bin/ld" ] && [ -f "$stg/System/Libraries/gnu_binutils/bin/ld.bfd" ]; then
            ln -f "$stg/System/Libraries/gnu_binutils/bin/ld" "$stg/System/Libraries/gnu_binutils/bin/ld.bfd"
        fi
        for cli in ar as ld nm objcopy objdump ranlib readelf size strings strip; do
            if [ -f "$stg/System/Libraries/gnu_binutils/bin/$cli" ]; then
                ln -f "$stg/System/Libraries/gnu_binutils/bin/$cli" "$stg/System/Commands/$cli"
            fi
        done
        if [ -d "$binutils_pkg/x86_64-pc-triesta" ]; then
            cp -a "$binutils_pkg/x86_64-pc-triesta" "$stg/System/Libraries/gnu_binutils/target/x86_64-pc-triesta"
            for tool in ar as ld ld.bfd nm objcopy objdump ranlib readelf strip; do
                if [ -f "$stg/System/Libraries/gnu_binutils/bin/$tool" ] && [ -f "$stg/System/Libraries/gnu_binutils/target/x86_64-pc-triesta/bin/$tool" ]; then
                    ln -f "$stg/System/Libraries/gnu_binutils/bin/$tool" "$stg/System/Libraries/gnu_binutils/target/x86_64-pc-triesta/bin/$tool"
                fi
            done
            cp -alf "$stg/System/Libraries/gnu_binutils/target/x86_64-pc-triesta" "$stg/System/Libraries/gcc/target/x86_64-pc-triesta"
            cp -alf "$stg/System/Libraries/gnu_binutils/target/x86_64-pc-triesta" "$stg/System/POSIX/Target/"
        fi
    fi
    if [ -d "$gcc_pkg/bin" ]; then
        mkdir -p "$stg/System/Libraries/gcc/bin" "$stg/System/Libraries/gcc/include" \
                 "$stg/System/Libraries/gcc/lib" "$stg/System/Libraries/gcc/libexec"
        cp -a "$gcc_pkg/bin/"* "$stg/System/Libraries/gcc/bin/"
        ln -f "$stg/System/Libraries/gcc/bin/"* "$stg/System/Commands/"
        if [ -f "$stg/System/Commands/gcc" ] && [ ! -f "$stg/System/Commands/cc" ]; then
            ln -f "$stg/System/Commands/gcc" "$stg/System/Commands/cc"
        fi
        [ -d "$gcc_pkg/include" ] && cp -a "$gcc_pkg/include/"* "$stg/System/Libraries/gcc/include/"
        [ -d "$gcc_pkg/lib" ] && cp -a "$gcc_pkg/lib/"* "$stg/System/Libraries/gcc/lib/"
        if [ -f "$stg/System/Libraries/gcc/lib/libstdc++.so" ]; then
            ln -f "$stg/System/Libraries/gcc/lib/libstdc++.so" "$stg/System/Libraries/libstdc++.so"
        fi
        [ -d "$gcc_pkg/libexec" ] && cp -a "$gcc_pkg/libexec/"* "$stg/System/Libraries/gcc/libexec/"
        cp -alf "$stg/System/Libraries/gcc/include/"* "$stg/System/POSIX/Include/"
        cp -alf "$stg/System/Libraries/gcc/lib/"* "$stg/System/POSIX/Lib/"
        mkdir -p "$stg/System/POSIX/Libexec"
        cp -alf "$stg/System/Libraries/gcc/libexec/"* "$stg/System/POSIX/Libexec/"
    fi
    chown -R 0:0 "$stg"
    chown -R 1000:1000 "$stg/Users/Common"
    chown -R 1001:1001 "$stg/Users/Guest"
    chmod 755 "$stg" "$stg/Users"
    chmod -R 755 "$stg/System"
    chmod 644 "$stg/System/Configuration/"*.ini "$stg/System/Configuration/"*.conf \
              "$stg/System/Configuration/nanorc" "$stg/System/Configuration/certs.pem"
    chmod 755 "$stg/System/Configuration/"*.sh "$stg/System/Configuration/"*.bat
    chmod 4755 "$stg/System/Commands/su" "$stg/System/Commands/passwd" "$stg/System/Commands/krnl"
    chmod 600 "$stg/System/Configuration/users.ini" \
              "$stg/System/Server/ssh/ssh_host_ed25519_key" "$stg/System/Server/ssh/ssh_host_ecdsa_key"
    chmod 644 "$stg/System/Server/ssh/sshd_config" "$stg/System/Server/ssh/ssh_config" "$stg/System/Server/ssh/"*.pub
    chmod 700 "$stg/System/Server/ssh-empty" "$stg/Users/Common" "$stg/Users/Guest"
    stamp_posix_ini "$stg"
    chmod 644 "$stg/System/Configuration/posix.ini"
    chown 0:0 "$stg/System/Configuration/posix.ini"
    rm -f "$rootfs_img"
    /usr/sbin/mke2fs -F -t ext4 -b 4096 -d "$stg" "$rootfs_img" 768M
}
stamp_posix_ini() {
    stg_root="$1"
    ini_file="$stg_root/System/Configuration/posix.ini"
    [ -f "$ini_file" ] || return 0
    python3 - "$stg_root" "$ini_file" <<'PYEOF'
import hashlib
import os
import sys

stg, ini_path = sys.argv[1], sys.argv[2]

def resolve_case(root, vpath):
    cur = root
    for part in [p for p in vpath.strip('/').split('/') if p]:
        exact = os.path.join(cur, part)
        if os.path.exists(exact):
            cur = exact
            continue
        if not os.path.isdir(cur):
            return None
        hit = None
        for entry in os.listdir(cur):
            if entry.lower() == part.lower():
                hit = os.path.join(cur, entry)
                break
        if not hit:
            return None
        cur = hit
    return cur

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()

def is_elf(path):
    try:
        with open(path, 'rb') as f:
            return f.read(4) == b'\x7fELF'
    except OSError:
        return False
lines = open(ini_path, 'r', encoding='utf-8').read().splitlines()
out = []
sec = ''
seen = set()
for raw in lines:
    s = raw.strip()
    if s.startswith('[') and s.endswith(']'):
        sec = s[1:-1].strip().lower()
        out.append(raw)
        continue
    if sec != 'omission_zone' or not s or s[0] in ';#' or '=' not in s:
        out.append(raw)
        continue
    left, right = s.split('=', 1)
    pat = left.strip()
    pledges = right.split('|', 1)[0].strip()
    resolved = resolve_case(stg, pat)
    if not resolved:
        continue
    if pat.endswith('/') and os.path.isdir(resolved):
        for dirpath, dirnames, filenames in os.walk(resolved):
            dirnames.sort()
            filenames.sort()
            for fn in filenames:
                fp = os.path.join(dirpath, fn)
                if os.path.isfile(fp) and not os.path.islink(fp) and is_elf(fp):
                    rel = '/' + os.path.relpath(fp, stg).replace(os.sep, '/')
                    if rel.lower() not in seen:
                        seen.add(rel.lower())
                        out.append(f'{rel}={pledges}|sha256:{sha256_file(fp)}')
    elif os.path.isfile(resolved):
        rel = '/' + os.path.relpath(resolved, stg).replace(os.sep, '/')
        h = sha256_file(resolved)
        if rel.lower() not in seen:
            seen.add(rel.lower())
            out.append(f'{rel}={pledges}|sha256:{h}')
        if rel.lower().endswith('.elf'):
            alias_rel = rel[:-4]
            alias_fp = resolve_case(stg, alias_rel)
            if alias_fp and os.path.isfile(alias_fp) and alias_rel.lower() not in seen:
                seen.add(alias_rel.lower())
                out.append(f'{alias_rel}={pledges}|sha256:{sha256_file(alias_fp)}')
with open(ini_path, 'w', encoding='utf-8', newline='\n') as f:
    f.write('\n'.join(out) + '\n')
PYEOF
}
mk_fat32() {
    rm -f "$fat32_img"
    dd if=/dev/zero of="$fat32_img" bs=1M count=64 status=none
    mformat -i "$fat32_img" -F ::
    for d in \
        System System/Commands System/Process System/Reserved System/Drivers \
        System/Server System/Server/ssh System/Server/ssh-empty System/IPC System/Runtime \
        System/Configuration System/Fonts System/Help System/Libraries \
        System/Libraries/tin32b System/Libraries/tin32b/docs \
        System/Libraries/tin32b/include System/Libraries/tin32b/include/triesta \
        System/Libraries/tin32b/lib System/Libraries/tin32b/src System/Libraries/tin32b/src/crt \
        System/Libraries/libc System/Libraries/libc/lib \
        System/Libraries/cryptography System/Libraries/cryptography/include System/Libraries/cryptography/lib \
        System/Libraries/zlib System/Libraries/zlib/include System/Libraries/zlib/lib \
        System/Libraries/ncurses System/Libraries/ncurses/include System/Libraries/ncurses/lib \
        System/Libraries/ncurses/terminfo System/Libraries/nano System/Libraries/nano/nano \
        System/POSIX System/POSIX/Include System/POSIX/Include/curl System/POSIX/Lib \
        Users Users/Common Users/Common/Desktop Users/Guest Users/Guest/Desktop
    do
        mmd -i "$fat32_img" "::/$d"
    done
    mcopy -i "$fat32_img" "$obj_dir/asi.elf" "$obj_dir/init.elf" "$obj_dir/shell.elf" ::/System/
    mcopy -i "$fat32_img" "$obj_dir/telnetd.elf" $OPENSSH_SERVER_ELFS ::/System/Server/
    mcopy -i "$fat32_img" base_fs/system/server/ssh/sshd_config base_fs/system/server/ssh/ssh_config ::/System/Server/ssh/
    for f in $CMD_ELFS "$NANO_ELF" "$CURL_ELF" $OPENSSH_CLIENT_ELFS; do
        [ -f "$f" ] || continue
        bn=$(basename "$f" .elf)
        mcopy -i "$fat32_img" "$f" "::/System/Commands/$bn"
    done
    mcopy -i "$fat32_img" pkgs/nano/syntax/*.nanorc ::/System/Libraries/nano/nano/
    mcopy -o -i "$fat32_img" base_fs/system/tin32b/* ::/System/Libraries/tin32b/docs/
    mcopy -o -i "$fat32_img" user/libs/libtin32b/include/triesta/* ::/System/Libraries/tin32b/include/triesta/
    mcopy -o -i "$fat32_img" "$LIBTIN32B_A" "$obj_dir/tin_crt0.o" user/libs/libtin32b/tin.ld mk/tin_gcc.sh ::/System/Libraries/tin32b/lib/
    mcopy -o -i "$fat32_img" user/libs/libtin32b/src/* ::/System/Libraries/tin32b/src/
    mcopy -o -i "$fat32_img" user/libs/libtin32b/crt/* ::/System/Libraries/tin32b/src/crt/
    mcopy -o -i "$fat32_img" "$LIBTIN32B_A" "$obj_dir/tin_crt0.o" ::/System/Libraries/libc/lib/
    mcopy -i "$fat32_img" base_fs/system/configuration/* ::/System/Configuration/
    if [ -d base_fs/system/fonts ]; then
        mcopy -i "$fat32_img" base_fs/system/fonts/* ::/System/Fonts/
    fi
    mcopy -i "$fat32_img" base_fs/system/help/*.txt ::/System/Help/
    mcopy -i "$fat32_img" "$LIBC_SO" ::/System/Libraries/libc/lib/libc.so
    mcopy -i "$fat32_img" "$LIBC_SO" "$LIBCRYPTO_SO" $CRYPTO_PKG_SO "$LIBZ_SO" "$LIBCURL_SO" ::/System/Libraries/
    mcopy -i "$fat32_img" "$LIBCRYPTO_A" "$LIBCRYPTO_SO" $CRYPTO_PKG_A $CRYPTO_PKG_SO ::/System/Libraries/cryptography/lib/
    mcopy -s -i "$fat32_img" user/libs/libcrypto/include/* pkgs/argon2id/include/argon2.h pkgs/blake2b/ref/blake2.h \
       pkgs/mbedtls/triesta_mbedtls_config.h pkgs/mbedtls/include/mbedtls pkgs/mbedtls/include/psa ::/System/Libraries/cryptography/include/
    mcopy -i "$fat32_img" "$LIBZ_A" "$LIBZ_SO" ::/System/Libraries/zlib/lib/
    mcopy -i "$fat32_img" pkgs/zlib/zlib.h pkgs/zlib/zconf.h ::/System/Libraries/zlib/include/
    mcopy -i "$fat32_img" "$LIBNCURSES_A" "$LIBNCURSES_SO" ::/System/Libraries/ncurses/lib/
    mcopy -i "$fat32_img" "$LIBNCURSES_A" ::/System/Libraries/ncurses/lib/libncurses.a
    mcopy -i "$fat32_img" "$LIBNCURSES_SO" ::/System/Libraries/ncurses/lib/libncurses.so
    mcopy -i "$fat32_img" $NCURSES_PUB_HDRS ::/System/Libraries/ncurses/include/
    mcopy -s -i "$fat32_img" pkgs/ncurses/terminfo/* ::/System/Libraries/ncurses/terminfo/
    mcopy -i "$fat32_img" \
       "$LIBC_A" "$LIBM_A" "$LIBPTHREAD_A" "$obj_dir/libc/crt0.o" "$obj_dir/libc/crti.o" "$obj_dir/libc/crtn.o" \
       "$LIBZ_A" "$LIBZ_SO" "$LIBCURL_A" "$LIBCURL_SO" \
       "$LIBNCURSES_A" "$LIBNCURSES_SO" "$LIBCRYPTO_A" "$LIBCRYPTO_SO" $CRYPTO_PKG_A $CRYPTO_PKG_SO ::/System/POSIX/Lib/
    mcopy -i "$fat32_img" "$LIBNCURSES_A" ::/System/POSIX/Lib/libncurses.a
    mcopy -i "$fat32_img" "$LIBNCURSES_A" ::/System/POSIX/Lib/libcurses.a
    mcopy -i "$fat32_img" "$LIBNCURSES_SO" ::/System/POSIX/Lib/libncurses.so
    mcopy -s -i "$fat32_img" \
       pkgs/zlib/zlib.h pkgs/zlib/zconf.h $NCURSES_PUB_HDRS user/libs/libcrypto/include/* \
       pkgs/argon2id/include/argon2.h pkgs/blake2b/ref/blake2.h pkgs/mbedtls/triesta_mbedtls_config.h \
       pkgs/mbedtls/include/mbedtls pkgs/mbedtls/include/psa ::/System/POSIX/Include/
    mcopy -i "$fat32_img" $CURL_PUB_HDRS ::/System/POSIX/Include/curl/
}
mk_uefi() {
    [ -f "$obj_dir/BOOTX64.EFI" ] || { echo "missing $obj_dir/BOOTX64.EFI"; exit 1; }
    [ -f "$obj_dir/kernel.bin" ] || { echo "missing $obj_dir/kernel.bin"; exit 1; }
    [ -f "$rootfs_img" ] || mk_rootfs
    esp=$(mktemp /tmp/triesta_esp.XXXXXX.img)
    trap 'rm -f "$esp"' EXIT
    dd if=/dev/zero of="$esp" bs=1M count=40 status=none
    mformat -i "$esp" -F -v TRIESTA_EFI ::
    mmd -i "$esp" ::/EFI ::/EFI/BOOT ::/EFI/TRIESTA
    mcopy -i "$esp" "$obj_dir/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI
    mcopy -i "$esp" "$obj_dir/kernel.bin" ::/EFI/TRIESTA/kernel.bin
    mcopy -i "$esp" "$obj_dir/kernel.bin" ::/kernel.bin
    python3 - "$esp" "$rootfs_img" "$uefi_img" <<'PYEOF'
import os
import struct
import sys
import uuid
import zlib

esp_path, rootfs_path, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
esp_sects = os.path.getsize(esp_path) // 512
rfs_sects = os.path.getsize(rootfs_path) // 512
esp_lba = 2048
rfs_lba = esp_lba + esp_sects
lu_ = rfs_lba + rfs_sects - 1
_tot_s = lu_ + 34

def guid_bytes(s):
    return uuid.UUID(s).bytes_le

esp_type = guid_bytes("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")
rfs_type = guid_bytes("0FC63DAF-8483-4772-8E79-3D69D8477DE4")
disk_guid = uuid.uuid4().bytes_le
entries = bytearray(128 * 128)
struct.pack_into("<16s16sQQQ", entries, 0, esp_type, uuid.uuid4().bytes_le, esp_lba, esp_lba + esp_sects - 1, 0)
entries[56:56 + 14] = "TRIESTA-EFI".encode("utf-16le")[:14].ljust(14, b"\x00")
struct.pack_into("<16s16sQQQ", entries, 128, rfs_type, uuid.uuid4().bytes_le, rfs_lba, rfs_lba + rfs_sects - 1, 0)
entries[128 + 56:128 + 56 + 22] = "TRIESTA-ROOT".encode("utf-16le")[:22].ljust(22, b"\x00")
ent_crc = zlib.crc32(entries) & 0xFFFFFFFF

def mk_gpt_hdr(cur_lba, alt_lba, part_lba):
    hdr = bytearray(512)
    struct.pack_into("<8sIIIIQQQQ16sQIII", hdr, 0,
        b"EFI PART", 0x00010000, 92, 0, 0,
        cur_lba, alt_lba, 34, lu_, disk_guid,
        part_lba, 128, 128, ent_crc)
    crc = zlib.crc32(hdr[:92]) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 16, crc)
    return hdr

mbr = bytearray(512)
struct.pack_into("<16s", mbr, 446, struct.pack("<BBBBBBBBII", 0x00, 0x00, 0x02, 0x00, 0xEE, 0xFF, 0xFF, 0xFF, 1, min(_tot_s - 1, 0xFFFFFFFF)))
mbr[510] = 0x55
mbr[511] = 0xAA
with open(out_path, "wb") as f:
    f.truncate(_tot_s * 512)
    f.seek(0)
    f.write(mbr)
    f.seek(512)
    f.write(mk_gpt_hdr(1, _tot_s - 1, 2))
    f.seek(2 * 512)
    f.write(entries)
    f.seek(esp_lba * 512)
    with open(esp_path, "rb") as ef:
        while True:
            b = ef.read(1048576)
            if not b:
                break
            f.write(b)
    f.seek(rfs_lba * 512)
    with open(rootfs_path, "rb") as rf:
        while True:
            b = rf.read(1048576)
            if not b:
                break
            f.write(b)
    f.seek((_tot_s - 33) * 512)
    f.write(entries)
    f.seek((_tot_s - 1) * 512)
    f.write(mk_gpt_hdr(_tot_s - 1, 1, _tot_s - 33))
PYEOF
}
case "$mode" in
    ext4|ext2) fakeroot sh "$0" _do_rootfs ;;
    _do_rootfs|_do_ext2) mk_rootfs ;;
    fat32) mk_fat32 ;;
    uefi) mk_uefi ;;
    *) echo "images.sh: unknown mode '$mode'" >&2; exit 1 ;;
esac

## end