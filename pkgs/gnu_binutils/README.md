# GNU Binutils 2.43.1 (TriestaOS Port)

Native GNU Binutils (`as`, `ld`, `ar`, `ranlib`, `nm`, `objcopy`, `objdump`,
`readelf`, `strip`, `size`, `strings`, `addr2line`, `c++filt`, `elfedit`)
configured for `x86_64-pc-triesta`.

## Contents

- `VERSION`: upstream version (`2.43.1`)
- `patches/binutils-2.43.1-triesta.patch`: BFD, GAS, LD, and `config.sub`
  target wiring for `x86_64-*-triesta*`
- `overlay/ld/emulparams/elf_x86_64_triesta.sh`: TriestaOS ELF64 linker
  emulation parameters
- `build.sh`: stages prebuilt target binaries into
  `binary_files/pkgs/gnu_binutils/usr` (or rebuilds from source when
  `REBUILD_TOOLCHAIN=1`)

## Configure Command

```sh
./configure \
  --build=x86_64-linux-gnu \
  --host=x86_64-pc-triesta \
  --target=x86_64-pc-triesta \
  --prefix=/usr \
  --with-sysroot=/ \
  --disable-nls \
  --disable-werror \
  --disable-gprofng \
  --enable-initfini-array=yes
```
