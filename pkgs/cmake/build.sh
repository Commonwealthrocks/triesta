#!/bin/sh
## pkgs/cmake/build.sh
## last updated: 02/12/2026
set -eu
unset MAKEFLAGS MFLAGS
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/cmake"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/cmake-$VER.tar.gz"
URL="https://github.com/Kitware/CMake/releases/download/v$VER/cmake-$VER.tar.gz"
if [ ! -f "$TARBALL" ]; then
    mkdir -p "$TC_SRC"
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
LIBSTDCXX_DIR="/tmp/_triesta_libstdcxx"
if [ ! -f "$LIBSTDCXX_DIR/usr/lib/libstdc++.a" ] || ! grep -q "define _GLIBCXX_HAS_GTHREADS 1" "$LIBSTDCXX_DIR/usr/include/c++/14.2.0/x86_64-pc-triesta/bits/c++config.h" 2>/dev/null; then
    GCC_VER="14.2.0"
    GCC_SRC="$TC_SRC/gcc-$GCC_VER"
    if [ ! -d "$GCC_SRC/libstdc++-v3" ]; then
        GCC_TB="$TC_SRC/gcc-$GCC_VER.tar.xz"
        [ -f "$GCC_TB" ] || { echo "missing $GCC_TB for libstdc++ POSIX build"; exit 1; }
        mkdir -p "$TC_SRC"
        tar -xf "$GCC_TB" -C "$TC_SRC"
    fi
    LIB_BLD="/tmp/_triesta_bld_libstdcxx"
    WRAP="/tmp/_triesta_wrap_cxx"
    GTHR="/tmp/_triesta_gthr_inc"
    rm -rf "$LIB_BLD" "$LIBSTDCXX_DIR" "$WRAP" "$GTHR"
    mkdir -p "$LIB_BLD" "$LIBSTDCXX_DIR" "$WRAP" "$GTHR"
    ln -sf "$GCC_SRC/libgcc/gthr-posix.h" "$GTHR/gthr-default.h"
    cat > "$WRAP/x86_64-pc-triesta-g++" <<EOF
#!/bin/sh
if [ "\$1" = "-v" ]; then
    "$TC_CROSS/x86_64-pc-triesta-g++" "\$@" 2>&1 | sed 's/^Thread model: single/Thread model: posix/' >&2
    exit 0
fi
exec "$TC_CROSS/x86_64-pc-triesta-g++" --sysroot="$SYSROOT" -I"$GTHR" "\$@"
EOF
    chmod +x "$WRAP/x86_64-pc-triesta-g++"
    (
        cd "$LIB_BLD"
        PATH="$TC_CROSS:$PATH" \
        "$GCC_SRC/libstdc++-v3/configure" \
            --host=x86_64-pc-triesta \
            --build=x86_64-linux-gnu \
            --prefix=/usr \
            --disable-shared \
            --enable-static \
            --disable-nls \
            --disable-libstdcxx-pch \
            CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
            CXX="$WRAP/x86_64-pc-triesta-g++" \
            CFLAGS="-O2" \
            CXXFLAGS="-O2 -D_GNU_SOURCE"
        PATH="$TC_CROSS:$PATH" make -j"$(nproc)"
        PATH="$TC_CROSS:$PATH" make DESTDIR="$LIBSTDCXX_DIR" install
    )
fi
WORK="/tmp/_triesta_src_cmake"
BLD="/tmp/_triesta_bld_cmake"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xzf "$TARBALL" -C "$WORK"
SRC="$WORK/cmake-$VER"
cp -a "$PKG_DIR/overlay/." "$SRC/"
patch -d "$SRC" -p1 -N < "$PKG_DIR/patches/cmake-$VER-triesta.patch"
cat > "$BLD/triesta-toolchain.cmake" <<EOF
set(CMAKE_SYSTEM_NAME TriestaOS)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_SYSROOT "$SYSROOT")
set(CMAKE_FIND_ROOT_PATH "$SYSROOT")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_C_COMPILER "$TC_CROSS/x86_64-pc-triesta-gcc")
set(CMAKE_CXX_COMPILER "$TC_CROSS/x86_64-pc-triesta-g++")
set(CMAKE_AR "$TC_CROSS/x86_64-pc-triesta-ar")
set(CMAKE_RANLIB "$TC_CROSS/x86_64-pc-triesta-ranlib")
set(CMAKE_C_FLAGS_INIT "-O2")
set(CMAKE_CXX_FLAGS_INIT "-O2 -nostdinc++ -isystem $LIBSTDCXX_DIR/usr/include/c++/14.2.0 -isystem $LIBSTDCXX_DIR/usr/include/c++/14.2.0/x86_64-pc-triesta -isystem $LIBSTDCXX_DIR/usr/include/c++/14.2.0/backward")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-L$LIBSTDCXX_DIR/usr/lib")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-L$LIBSTDCXX_DIR/usr/lib")
set(CMAKE_CXX_STANDARD_LIBRARIES "-llzma -lz")
EOF
GEN_ARGS=""
if command -v ninja >/dev/null 2>&1; then
    GEN_ARGS="-G Ninja"
fi
cmake -S "$SRC" -B "$BLD" \
    $GEN_ARGS \
    -DCMAKE_TOOLCHAIN_FILE="$BLD/triesta-toolchain.cmake" \
    -DCMAKE_MODULE_PATH="$PKG_DIR/overlay/Modules" \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_CursesDialog=OFF \
    -DBUILD_QtDialog=OFF \
    -DBUILD_TESTING=OFF \
    -DCMAKE_USE_SYSTEM_ZLIB=ON \
    -DCMAKE_USE_SYSTEM_CURL=ON \
    -DCMAKE_USE_SYSTEM_LIBARCHIVE=ON \
    -DCMAKE_USE_SYSTEM_LIBLZMA=ON \
    -DZLIB_LIBRARY="$SYSROOT/usr/lib/libz.so" \
    -DZLIB_INCLUDE_DIR="$SYSROOT/usr/include" \
    -DCURL_LIBRARY="$SYSROOT/usr/lib/libcurl.so" \
    -DCURL_INCLUDE_DIR="$SYSROOT/usr/include" \
    -DLibArchive_LIBRARY="$SYSROOT/usr/lib/libarchive.a" \
    -DLibArchive_INCLUDE_DIR="$SYSROOT/usr/include" \
    -DLIBLZMA_LIBRARY="$SYSROOT/usr/lib/liblzma.a" \
    -DLIBLZMA_INCLUDE_DIR="$SYSROOT/usr/include" \
    -DKWSYS_LFS_WORKS=0 \
    -DKWSYS_LFS_WORKS__TRYRUN_OUTPUT="" \
    -DCMake_HAVE_CXX_FILESYSTEM=1 \
    -DCMake_HAVE_CXX_FILESYSTEM__TRYRUN_OUTPUT=""
cmake --build "$BLD" -j"$(nproc)"
INST="/tmp/_triesta_inst_cmake"
rm -rf "$INST"
mkdir -p "$INST"
DESTDIR="$INST" cmake --install "$BLD"
rm -rf "$INST/usr/doc" "$INST/usr/man" "$INST/usr/share/doc" "$INST/usr/share/man" \
       "$INST/usr/share/vim" "$INST/usr/share/emacs" "$INST/usr/share/bash-completion" \
       "$INST/usr/share/aclocal" "$INST"/usr/share/cmake-*/Help
for bin in cmake ctest cpack; do
    if [ -f "$INST/usr/bin/$bin" ]; then
        "$TC_CROSS/x86_64-pc-triesta-strip" "$INST/usr/bin/$bin"
    fi
done
rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR"
cp -a "$INST/." "$OUT_DIR/"

## end