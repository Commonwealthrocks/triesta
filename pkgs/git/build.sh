#!/bin/sh
## pkgs/git/build.sh
## last updated: 20/12/2026
set -eu
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$PKG_DIR/../.." && pwd)"
OBJ_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}"
OUT_DIR="$OBJ_DIR/pkgs/git"
TC_SRC="${TRIESTA_TOOLCHAIN_SRC:-$HOME/triesta-toolchain/src}"
TC_CROSS="${TRIESTA_TOOLCHAIN_CROSS:-$HOME/triesta-toolchain/opt/cross/bin}"
SYSROOT="${SYSROOT:-$HOME/triesta-toolchain/sysroot}"
VER="$(tr -d ' \r\n' < "$PKG_DIR/VERSION")"
TARBALL="$TC_SRC/git-$VER.tar.xz"
URL="https://mirrors.edge.kernel.org/pub/software/scm/git/git-$VER.tar.xz"
mkdir -p "$TC_SRC"
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL" "$URL"
fi
(cd "$TC_SRC" && sha256sum -c "$PKG_DIR/SHA256")
WORK="/tmp/_triesta_src_git"
rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR"
tar -xf "$TARBALL" -C "$WORK"
SRC="$WORK/git-$VER"
cat > "$WORK/curl-config" <<'EOF'
#!/bin/sh
case "$1" in
    --vernum) echo "081700" ;;
    --cflags) echo "" ;;
    --libs) echo "-lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz" ;;
    --version) echo "libcurl 8.23.0" ;;
    *) echo "" ;;
esac
EOF
chmod +x "$WORK/curl-config"
cat > "$SRC/config.mak" <<EOF
CC = x86_64-pc-triesta-gcc --sysroot=$SYSROOT
AR = x86_64-pc-triesta-ar
STRIP = x86_64-pc-triesta-strip
CFLAGS = -O2
LDFLAGS = --sysroot=$SYSROOT
prefix = /usr
sysconfdir = /System/Configuration
SHELL_PATH = /bin/sh
PERL_PATH = /usr/bin/perl
DEFAULT_PAGER = cat
DEFAULT_EDITOR = nano
NO_OPENSSL = YesPlease
NO_GETTEXT = YesPlease
NO_TCLTK = YesPlease
NO_EXPAT = YesPlease
NO_ICONV = YesPlease
NO_PYTHON = YesPlease
NO_GITWEB = YesPlease
NO_NSEC = YesPlease
NO_SYMLINK_HEAD = YesPlease
NO_REGEX = NeedsStartEnd
NO_HSTRERROR = YesPlease
NO_STRLCPY = YesPlease
NO_MEMMEM = YesPlease
NO_STRCASESTR = YesPlease
NO_GECOS_IN_PWENT = YesPlease
NO_IPV6 = YesPlease
HAVE_DEV_TTY = YesPlease
HAVE_PATHS_H = YesPlease
HAVE_CLOCK_GETTIME = YesPlease
HAVE_CLOCK_MONOTONIC = YesPlease
CURL_CONFIG = $WORK/curl-config
PTHREAD_LIBS = -lpthread
EOF
(
    cd "$SRC"
    PATH="$TC_CROSS:$PATH" make -j"$(nproc)" \
        uname_S=TriestaOS uname_M=x86_64 uname_R=0.2.0 uname_V=0.2.0 \
        all
    for bin in git git-daemon git-http-backend git-http-fetch git-imap-send \
               git-remote-http git-sh-i18n--envsubst git-shell scalar; do
        if [ -f "$SRC/$bin" ]; then
            "$TC_CROSS/x86_64-pc-triesta-strip" "$SRC/$bin" || true
        fi
    done
    PATH="$TC_CROSS:$PATH" make \
        uname_S=TriestaOS uname_M=x86_64 uname_R=0.2.0 uname_V=0.2.0 \
        DESTDIR="$OUT_DIR" install
)
rm -rf "$WORK"

## end