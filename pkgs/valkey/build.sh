#!/bin/sh
## pkgs/valkey/build.sh
## last updated: 27/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/valkey"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/valkey-$VER.tar.gz"
URL="https://github.com/valkey-io/valkey/archive/refs/tags/$VER.tar.gz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_valkey"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/valkey-$VER"
sed -i 's/#ifdef __linux__\n#define HAVE_EPOLL 1/#if defined(__linux__) || defined(__triesta__)\n#define HAVE_EPOLL 1/' "$SRC/src/config.h" || true
python3 - "$SRC/src/config.h" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
s = s.replace("#ifdef __linux__\n#define HAVE_EPOLL 1", "#if defined(__linux__) || defined(__triesta__)\n#define HAVE_EPOLL 1")
s = s.replace("#if defined(__linux__) || defined(__FreeBSD__) || defined(OpenBSD5_7)", "#if defined(__linux__) || defined(__triesta__) || defined(__FreeBSD__) || defined(OpenBSD5_7)")
s = s.replace("#if defined(__linux__) || defined(__FreeBSD__) || defined(OpenBSD5_7)", "#if defined(__linux__) || defined(__triesta__) || defined(__FreeBSD__) || defined(OpenBSD5_7)")
open(p, "w").write(s)
PY
(
    cd "$SRC"
    PATH="$TC_CROSS:/usr/local/bin:/usr/bin:/bin" \
    make -j"$(nproc)" -C src \
        uname_S=Triesta \
        uname_M=x86_64 \
        CC="x86_64-pc-triesta-gcc --sysroot=$SYSROOT" \
        CXX="x86_64-pc-triesta-g++ --sysroot=$SYSROOT" \
        AR="x86_64-pc-triesta-ar" \
        RANLIB="x86_64-pc-triesta-ranlib" \
        MALLOC=libc \
        USE_SYSTEMD=no \
        BUILD_TLS=no \
        OPTIMIZATION="-O2" \
        CFLAGS="-O2 -D__triesta__ -I$SYSROOT/usr/include" \
        LDFLAGS="--sysroot=$SYSROOT -L$SYSROOT/usr/lib" \
        valkey-server valkey-cli valkey-benchmark
    mkdir -p "$OUT_DIR/usr/bin"
    cp src/valkey-server src/valkey-cli src/valkey-benchmark "$OUT_DIR/usr/bin/"
    "$TC_CROSS/x86_64-pc-triesta-strip" \
        "$OUT_DIR/usr/bin/valkey-server" \
        "$OUT_DIR/usr/bin/valkey-cli" \
        "$OUT_DIR/usr/bin/valkey-benchmark" || true
)
rm -rf "$WORK"

## end