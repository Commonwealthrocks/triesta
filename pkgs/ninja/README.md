# **Ninja 1.13.1 (TriestaOS port)**

Upstream version pinned in `VERSION`; checksum in teh `SHA256` file.

## **Build**
Cross-compiled with `x86_64-pc-triesta-g++` (`C++17`) using `ppoll()` + `posix_spawn()`...
```sh
sh pkgs/ninja/build.sh
```

Outputs in `binary_files/pkgs/ninja/usr/bin/ninja`.