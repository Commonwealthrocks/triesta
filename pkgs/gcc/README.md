# **GCC 14.2.0 (TriestaOS port)**
Native GNU Compiler Collection (`gcc`, `g++`, `cc1`, `cc1plus`,
`libgcc`, `libstdc++`) configured for `x86_64-pc-triesta`.

## **Contents**
- `VERSION`: upstream version (`14.2.0`).
- `patches/gcc-14.2.0-triesta.patch`: target config, `libgcc`,
  `fixincludes`, and `libstdc++` changes for `*-*-triesta*`.
- `overlay/gcc/config/triesta.h`: TriestaOS spec n' built-in macros.
- `build.sh`: stages prebuilt target binaries into.
  `binary_files/pkgs/gcc/usr` (or rebuilds from source when
  `REBUILD_TOOLCHAIN=1`).

## **cc**
```sh
./configure \
  --build=x86_64-linux-gnu \
  --host=x86_64-pc-triesta \
  --target=x86_64-pc-triesta \
  --prefix=/usr \
  --with-sysroot=/ \
  --enable-languages=c,c++ \
  --disable-nls \
  --disable-werror \
  --disable-multilib \
  --disable-shared \
  --disable-bootstrap \
  --disable-lto \
  --disable-plugin \
  --enable-threads=single \
  --enable-initfini-array=yes \
  --disable-libsanitizer \
  --disable-libvtv \
  --disable-libquadmath \
  --disable-libgomp \
  --disable-libssp \
  --disable-libcc1 \
  --without-isl
```