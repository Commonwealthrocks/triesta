#!/bin/sh
## pkgs/ninja/build.sh
## last updated: 28/11/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/ninja/usr/bin"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/ninja-$VER.tar.gz"
URL="https://github.com/ninja-build/ninja/archive/refs/tags/v$VER.tar.gz"
if [ ! -f "$TARBALL" ]; then
    mkdir -p "$TC_SRC"
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_ninja"
BLD="/tmp/_triesta_bld_ninja"
rm -rf "$WORK" "$BLD" "$OBJ_DIR/pkgs/ninja"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xzf "$TARBALL" -C "$WORK"
SRC="$WORK/ninja-$VER"
patch -d "$SRC" -p1 -N < "$PKG_DIR/patches/ninja-$VER-triesta.patch"
CXX="$TC_CROSS/x86_64-pc-triesta-g++"
CXXFLAGS="--sysroot=$SYSROOT -std=c++17 -O2 -DUSE_PPOLL=1 -I$SRC/src"
SRCS="
build_log.cc
build.cc
clean.cc
clparser.cc
depfile_parser.cc
dyndep.cc
dyndep_parser.cc
debug_flags.cc
deps_log.cc
disk_interface.cc
edit_distance.cc
elide_middle.cc
eval_env.cc
graph.cc
graphviz.cc
jobserver.cc
jobserver-posix.cc
json.cc
lexer.cc
line_printer.cc
manifest_parser.cc
metrics.cc
missing_deps.cc
parser.cc
real_command_runner.cc
state.cc
status_printer.cc
string_piece_util.cc
subprocess-posix.cc
util.cc
version.cc
ninja.cc
"
OBJS=""
for s in $SRCS; do
    obj="$BLD/${s%.cc}.o"
    OBJS="$OBJS $obj"
done
(
    cd "$BLD"
    pids=""
    for s in $SRCS; do
        "$CXX" $CXXFLAGS -c "$SRC/src/$s" -o "$BLD/${s%.cc}.o" &
        pids="$pids $!"
    done
    for pid in $pids; do
        wait "$pid"
    done
    "$CXX" --sysroot="$SYSROOT" -o "$OUT_DIR/ninja" $OBJS
    "$TC_CROSS/x86_64-pc-triesta-strip" "$OUT_DIR/ninja"
)

## end