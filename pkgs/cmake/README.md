# **CMake 4.5.1 (TriestaOS port)**

Upstream version pinned in `VERSION`; checksum in the `SHA256` file.

## **Features**
- `Modules/Platform/TriestaOS.cmake` n' `Linker/TriestaOS-*.cmake` for native and cross builds.
- `"Triesta Makefiles"` generator (`cmGlobalTriestaMakefileGenerator`) alongside `"Unix Makefiles"` and `Ninja`.
- Bundled `libuv` **TriestaOS** backend using `posix-poll`, `posix-hrtime`, `statvfs`, `futimens`, and `sysinfo`.
- Links aginst Triesta system `zlib`, `libcurl` (`mbedTLS`), `libarchive`, and `liblzma`.

## **Build**
```sh
sh pkgs/cmake/build.sh
```
Outputs in `binary_files/pkgs/cmake/usr/`.