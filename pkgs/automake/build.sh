#!/bin/sh
## pkgs/automake/build.sh
## last updated: 26/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/automake"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/automake-$VER.tar.xz"
URL="https://ftp.gnu.org/gnu/automake/automake-$VER.tar.xz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_automake"
BLD="/tmp/_triesta_bld_automake"
rm -rf "$WORK" "$BLD" "$OUT_DIR"
mkdir -p "$WORK" "$BLD" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/automake-$VER"
for sub in "$SRC/lib/config.sub" "$SRC/config.sub"; do
    if [ -f "$sub" ] && ! grep -q "triesta\*" "$sub"; then
        sed -i 's/minix\*/minix* | triesta*/g' "$sub"
    fi
done
# build a tiny local autoconf host wrapper pointing to staged autoconf 2.72
AC_STG="$OBJ_DIR/pkgs/autoconf/usr"
AC_WRAP="/tmp/_triesta_ac_wrap"
rm -rf "$AC_WRAP"
mkdir -p "$AC_WRAP"
cat > "$AC_WRAP/autom4te" <<EOF
#!/bin/sh
export autom4te_perllibdir="$AC_STG/share/autoconf"
export AC_MACRODIR="$AC_STG/share/autoconf"
export trailer_m4="$AC_STG/share/autoconf/autoconf/trailer.m4"
exec /usr/bin/perl -I "$AC_STG/share/autoconf" "$AC_STG/bin/autom4te" --prepend-include="$AC_STG/share/autoconf" "\$@"
EOF
cat > "$AC_WRAP/autoconf" <<EOF
#!/bin/sh
export AUTOM4TE="$AC_WRAP/autom4te"
export autom4te_perllibdir="$AC_STG/share/autoconf"
export AC_MACRODIR="$AC_STG/share/autoconf"
export trailer_m4="$AC_STG/share/autoconf/autoconf/trailer.m4"
exec sh "$AC_STG/bin/autoconf" "\$@"
EOF
chmod +x "$AC_WRAP/autom4te" "$AC_WRAP/autoconf"
(
    cd "$BLD"
    PATH="$AC_WRAP:$PATH" \
    AUTOCONF="$AC_WRAP/autoconf" \
    AUTOM4TE="$AC_WRAP/autom4te" \
    PERL=/usr/bin/perl \
    "$SRC/configure" \
        --prefix=/usr
    PATH="$AC_WRAP:$PATH" AUTOCONF="$AC_WRAP/autoconf" AUTOM4TE="$AC_WRAP/autom4te" make -j"$(nproc)"
    PATH="$AC_WRAP:$PATH" AUTOCONF="$AC_WRAP/autoconf" AUTOM4TE="$AC_WRAP/autom4te" make DESTDIR="$OUT_DIR" install
    for f in "$OUT_DIR/usr/bin/aclocal" "$OUT_DIR/usr/bin/aclocal-1.17" \
             "$OUT_DIR/usr/bin/automake" "$OUT_DIR/usr/bin/automake-1.17"; do
        if [ -f "$f" ]; then
            sed -i 's|/tmp/_triesta_ac_wrap/autom4te|/usr/bin/autom4te|g; s|/tmp/_triesta_ac_wrap/autoconf|/usr/bin/autoconf|g' "$f"
        fi
    done
)
rm -rf "$WORK" "$BLD" "$AC_WRAP"

## end