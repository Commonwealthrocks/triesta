#!/bin/sh
## fuzz_run.sh
## last updated: 16/12/2026
set -eu
ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
FUZZ_DIR="$ROOT_DIR/fuzz"
OUT_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}/fuzz"
BIN_DIR="$OUT_DIR/bin"
CORPUS_DIR="$OUT_DIR/corpus"
CRASH_DIR="$OUT_DIR/crashes"
LOG_DIR="$OUT_DIR/logs"
PID_DIR="$OUT_DIR/pids"
TARGETS="${FUZZ_TARGETS:-fuzz_path fuzz_ini fuzz_net fuzz_elf fuzz_malloc fuzz_perm fuzz_libc fuzz_ext4 fuzz_gpt}"
FUZZ_RUNS="${FUZZ_RUNS:-2000000}"
FUZZ_REPORT_EVERY="${FUZZ_REPORT_EVERY:-500000}"
FUZZ_MAX_LEN="${FUZZ_MAX_LEN:-2048}"
CC_FUZZ="${CC_FUZZ:-clang}"
COMMON_FLAGS="-std=gnu17 -O1 -g -fno-omit-frame-pointer -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -Wall -Wextra -Wno-unused-parameter -Ifuzz -Ifuzz/include_shim -Ikrnl"
target_max_len() {
    case "$1" in
        fuzz_ext4) echo 524288 ;;
        fuzz_gpt) echo 65536 ;;
        *) echo "$FUZZ_MAX_LEN" ;;
    esac
}
prep_dirs() {
    mkdir -p "$BIN_DIR" "$LOG_DIR" "$PID_DIR"
    for _dt in $TARGETS; do
        mkdir -p "$CORPUS_DIR/$_dt" "$CRASH_DIR/$_dt"
    done
    if [ ! -f "$CORPUS_DIR/fuzz_ini/posix.ini" ] && [ -f "$ROOT_DIR/base_fs/system/configuration/posix.ini" ]; then
        printf '\x01' > "$CORPUS_DIR/fuzz_ini/posix.ini"
        cat "$ROOT_DIR/base_fs/system/configuration/posix.ini" >> "$CORPUS_DIR/fuzz_ini/posix.ini"
    fi
    if [ ! -f "$CORPUS_DIR/fuzz_perm/seed_basic" ]; then
        printf '\x01\x01\x05\x20[subsystem]\nenabled=true\nrequire_hash=false\n\x00\x05stdio\x01\x0d/Users/Common\x02rw\x02\x0e/Users/Common2\x03\x00\x00\x00' > "$CORPUS_DIR/fuzz_perm/seed_basic"
    fi
    if [ ! -f "$CORPUS_DIR/fuzz_path/seed_win" ]; then
        printf '\x00\x0e/Users/CommonC:\\System\\Help' > "$CORPUS_DIR/fuzz_path/seed_win"
        printf '\x01\x06/mnt/c/C:/Users/../Users/Common' > "$CORPUS_DIR/fuzz_path/seed_slash_c"
    fi
    if command -v mkfs.ext4 >/dev/null 2>&1; then
        if [ ! -f "$CORPUS_DIR/fuzz_ext4/seed_1k.img" ]; then
            dd if=/dev/zero of="$CORPUS_DIR/fuzz_ext4/seed_1k.img" bs=1K count=256 status=none
            rm -rf /tmp/fz_e4_1k && mkdir -p /tmp/fz_e4_1k/sub
            printf 'hello ext4 1k\n' > /tmp/fz_e4_1k/hello.txt
            ln -s hello.txt /tmp/fz_e4_1k/link1
            mkfs.ext4 -q -b 1024 -I 256 -O extent,metadata_csum -d /tmp/fz_e4_1k "$CORPUS_DIR/fuzz_ext4/seed_1k.img"
            rm -rf /tmp/fz_e4_1k
        fi
        if [ ! -f "$CORPUS_DIR/fuzz_ext4/seed_4k.img" ]; then
            dd if=/dev/zero of="$CORPUS_DIR/fuzz_ext4/seed_4k.img" bs=1K count=512 status=none
            rm -rf /tmp/fz_e4_4k && mkdir -p /tmp/fz_e4_4k/dir
            printf 'hello ext4 4k\n' > /tmp/fz_e4_4k/dir/file.txt
            mkfs.ext4 -q -b 4096 -I 256 -O extent,metadata_csum -d /tmp/fz_e4_4k "$CORPUS_DIR/fuzz_ext4/seed_4k.img"
            rm -rf /tmp/fz_e4_4k
        fi
        if [ ! -f "$CORPUS_DIR/fuzz_ext4/seed_1k_nocsum.img" ]; then
            dd if=/dev/zero of="$CORPUS_DIR/fuzz_ext4/seed_1k_nocsum.img" bs=1K count=256 status=none
            rm -rf /tmp/fz_e4_nc && mkdir -p /tmp/fz_e4_nc/sub
            printf 'hello ext4 nocsum\n' > /tmp/fz_e4_nc/hello.txt
            ln -s hello.txt /tmp/fz_e4_nc/link1
            mkfs.ext4 -q -b 1024 -I 256 -O extent,^metadata_csum,^has_journal -d /tmp/fz_e4_nc "$CORPUS_DIR/fuzz_ext4/seed_1k_nocsum.img"
            rm -rf /tmp/fz_e4_nc
        fi
    fi
    if [ ! -f "$CORPUS_DIR/fuzz_gpt/seed_gpt.img" ] && command -v python3 >/dev/null 2>&1; then
        python3 - "$CORPUS_DIR/fuzz_gpt" <<'PY'
import os
import struct
import sys
import zlib

out_dir = sys.argv[1]
total_sects = 128
disk = bytearray(total_sects * 512)
disk[446 + 4] = 0xEE
struct.pack_into("<II", disk, 446 + 8, 1, total_sects - 1)
disk[510] = 0x55; disk[511] = 0xAA
ents = bytearray(128 * 128)
ents[0:16] = bytes([0xAF,0x3D,0xC6,0x0F,0x83,0x84,0x72,0x47,0x8E,0x79,0x3D,0x69,0xD8,0x47,0x7D,0xE4])
ents[16:32] = bytes(range(1, 17))
struct.pack_into("<QQQ", ents, 32, 34, 90, 0)
part_crc = zlib.crc32(ents) & 0xFFFFFFFF

def hdr(my_lba, alt_lba, part_lba):
    h = bytearray(512)
    h[0:8] = b"EFI PART"
    struct.pack_into("<III", h, 8, 0x00010000, 92, 0)
    struct.pack_into("<QQQQ", h, 24, my_lba, alt_lba, 34, 94)
    struct.pack_into("<QIII", h, 72, part_lba, 128, 128, part_crc)
    struct.pack_into("<I", h, 16, zlib.crc32(h[:92]) & 0xFFFFFFFF)
    return h

disk[512:1024] = hdr(1, total_sects - 1, 2)
disk[1024:1024+16384] = ents
disk[(total_sects-33)*512:(total_sects-1)*512] = ents
disk[(total_sects-1)*512:total_sects*512] = hdr(total_sects - 1, 1, total_sects - 33)
open(os.path.join(out_dir, "seed_gpt.img"), "wb").write(disk)
disk[512 + 16] ^= 0x55
open(os.path.join(out_dir, "seed_gpt_corrupt_pri.img"), "wb").write(disk)
PY
    fi
}
mk_all() {
    prep_dirs
    cd "$ROOT_DIR"
    "$CC_FUZZ" $COMMON_FLAGS \
        fuzz/fuzz_path.c fuzz/fuzz_stubs.c krnl/fs/path_handler.c \
        -o "$BIN_DIR/fuzz_path"
    "$CC_FUZZ" $COMMON_FLAGS \
        fuzz/fuzz_ini.c fuzz/fuzz_stubs.c krnl/dlib/ini.c \
        -o "$BIN_DIR/fuzz_ini"
    "$CC_FUZZ" $COMMON_FLAGS \
        fuzz/fuzz_net.c fuzz/fuzz_stubs.c \
        krnl/net/net.c krnl/net/arp.c krnl/net/icmp.c krnl/net/udp.c \
        krnl/net/dhcp.c krnl/net/ipv4.c \
        krnl/net/tcp/tcp_core.c krnl/net/tcp/tcp_rx.c \
        krnl/net/tcp/tcp_legacy.c krnl/net/tcp/tcp_sock.c \
        -o "$BIN_DIR/fuzz_net"
    "$CC_FUZZ" $COMMON_FLAGS \
        fuzz/fuzz_elf.c fuzz/fuzz_stubs.c krnl/exec/elf_reloc.c krnl/exec/elf_dyn_sym.c \
        -o "$BIN_DIR/fuzz_elf"
    "$CC_FUZZ" -std=gnu17 -O1 -g -fno-omit-frame-pointer \
        -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
        -Wall -Wextra -Wno-unused-parameter -Ifuzz \
        fuzz/fuzz_malloc.c \
        -x c -include fuzz/fuzz_malloc_defs.h -Ifuzz/malloc_shim \
        user/libs/libc/src/stdlib/malloc.c \
        -o "$BIN_DIR/fuzz_malloc"
    "$CC_FUZZ" $COMMON_FLAGS \
        fuzz/fuzz_perm.c fuzz/fuzz_stubs.c \
        krnl/security/sandbox.c krnl/fs/vfs/vfs_perm.c \
        krnl/syscalls/sys_cred.c krnl/exec/elf_security.c \
        krnl/posix/posix_policy.c krnl/dlib/ini.c krnl/fs/path_handler.c \
        -o "$BIN_DIR/fuzz_perm"
    mkdir -p "$OUT_DIR/obj_libc"
    for lc_src in \
        user/libs/libc/src/stdio/stdio_printf.c \
        user/libs/libc/src/stdio/stdio_scanf.c \
        user/libs/libc/src/stdlib/strtol.c \
        user/libs/libc/src/fnmatch.c \
        user/libs/libc/src/stdlib/stdlib_misc.c; do
        lc_obj="$OUT_DIR/obj_libc/$(basename "$lc_src" .c).o"
        "$CC_FUZZ" -c -std=gnu17 -O1 -g -fno-omit-frame-pointer \
            -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=all \
            -D_LIBC_STAT_COMPAT_IMPL \
            -Wall -Wextra -Wno-unused-parameter -Ifuzz \
            -include fuzz/fuzz_libc_defs.h -Iuser/libs/libc/include -Iuser/libs/libc/src/stdio \
            "$lc_src" -o "$lc_obj"
    done
    "$CC_FUZZ" -std=gnu17 -O1 -g -fno-omit-frame-pointer \
        -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
        -Wall -Wextra -Wno-unused-parameter -Ifuzz \
        fuzz/fuzz_libc.c "$OUT_DIR"/obj_libc/*.o \
        -o "$BIN_DIR/fuzz_libc"
    "$CC_FUZZ" $COMMON_FLAGS \
        fuzz/fuzz_ext4.c fuzz/fuzz_stubs.c \
        krnl/fs/ext4/ext4.c krnl/fs/ext4/ext4_block.c \
        krnl/fs/ext4/ext4_dir.c krnl/fs/ext4/ext4_extent.c \
        krnl/fs/ext4/ext4_jbd2.c krnl/fs/ext4/ext4_crc32c.c \
        krnl/fs/ext4/ext4_pcache.c \
        -o "$BIN_DIR/fuzz_ext4"
    "$CC_FUZZ" $COMMON_FLAGS \
        fuzz/fuzz_gpt.c fuzz/fuzz_stubs.c krnl/drivers/blkdev.c \
        -o "$BIN_DIR/fuzz_gpt"
}
run_one_fg() {
    t="$1"
    runs="$2"
    mlen="$(target_max_len "$t")"
    FUZZ_TARGET="$t" FUZZ_REPORT_EVERY="$FUZZ_REPORT_EVERY" \
        "$BIN_DIR/$t" \
        -verbosity=0 \
        -max_len="$mlen" \
        -runs="$runs" \
        -artifact_prefix="$CRASH_DIR/$t/" \
        "$CORPUS_DIR/$t" 2>"$LOG_DIR/$t.err" || {
            rc=$?
            echo "fuzz: $t status=CRASH rc=$rc stderr=$LOG_DIR/$t.err"
            tail -n 25 "$LOG_DIR/$t.err" >&2 || true
            return "$rc"
        }
}
cmd="${1:-run}"
shift || true

case "$cmd" in
    build)
        mk_all
        ;;
    run)
        mk_all
        for t in $TARGETS; do
            run_one_fg "$t" "$FUZZ_RUNS"
        done
        ;;
    start)
        mk_all
        for t in $TARGETS; do
            pid_file="$PID_DIR/$t.pid"
            if [ -f "$pid_file" ] && kill -0 "$(cat "$pid_file")" 2>/dev/null; then
                printf "fuzz: %-12s already running pid=%s\n" "$t" "$(cat "$pid_file")"
                continue
            fi
            : > "$LOG_DIR/$t.log"
            : > "$LOG_DIR/$t.err"
            mlen="$(target_max_len "$t")"
            FUZZ_TARGET="$t" FUZZ_REPORT_EVERY="$FUZZ_REPORT_EVERY" \
                nohup "$BIN_DIR/$t" \
                -verbosity=0 \
                -max_len="$mlen" \
                -runs=-1 \
                -artifact_prefix="$CRASH_DIR/$t/" \
                "$CORPUS_DIR/$t" >"$LOG_DIR/$t.log" 2>"$LOG_DIR/$t.err" </dev/null &
            echo "$!" > "$pid_file"
            printf "fuzz: %-12s started pid=%s log=%s\n" "$t" "$!" "$LOG_DIR/$t.log"
        done
        ;;
    status)
        printf "%-13s %-7s %-8s %-10s %-10s %-9s %s\n" \
            "target" "pid" "state" "iters" "rate" "elapsed" "crashes"
        for t in $TARGETS; do
            pid="-"
            state="STOPPED"
            if [ -f "$PID_DIR/$t.pid" ]; then
                pid="$(cat "$PID_DIR/$t.pid")"
                if kill -0 "$pid" 2>/dev/null; then
                    state="RUNNING"
                else
                    state="EXITED"
                fi
            fi
            crashes=0
            first_crash=""
            for cf in "$CRASH_DIR/$t"/crash-* "$CRASH_DIR/$t"/oom-* "$CRASH_DIR/$t"/timeout-*; do
                if [ -e "$cf" ]; then
                    crashes=$((crashes + 1))
                    [ -z "$first_crash" ] && first_crash="$cf"
                fi
            done
            [ "$crashes" -gt 0 ] && [ "$state" != "RUNNING" ] && state="CRASH"
            last_line=""
            [ -f "$LOG_DIR/$t.log" ] && last_line="$(tail -n 1 "$LOG_DIR/$t.log" 2>/dev/null || true)"
            iters="$(echo "$last_line" | sed -n 's/.*\(iters\|done\)= *\([0-9]*\).*/\2/p')"
            rate="$(echo "$last_line" | sed -n 's/.*rate= *\([^ ]*\).*/\1/p')"
            elapsed="$(echo "$last_line" | sed -n 's/.*elapsed= *\([^ ]*\).*/\1/p')"
            [ -z "$iters" ] && iters="0"
            [ -z "$rate" ] && rate="-"
            [ -z "$elapsed" ] && elapsed="-"
            crash_col="$crashes"
            [ -n "$first_crash" ] && crash_col="$crashes ($first_crash)"
            printf "%-13s %-7s %-8s %-10s %-10s %-9s %s\n" \
                "$t" "$pid" "$state" "$iters" "$rate" "$elapsed" "$crash_col"
        done
        ;;
    stop)
        for t in $TARGETS; do
            pid_file="$PID_DIR/$t.pid"
            if [ -f "$pid_file" ]; then
                pid="$(cat "$pid_file")"
                if kill -0 "$pid" 2>/dev/null; then
                    kill -TERM "$pid" 2>/dev/null || true
                    sleep 0.2
                    kill -0 "$pid" 2>/dev/null && kill -KILL "$pid" 2>/dev/null || true
                    summary=""
                    [ -f "$LOG_DIR/$t.log" ] && summary="$(tail -n 1 "$LOG_DIR/$t.log" 2>/dev/null || true)"
                    if [ -n "$summary" ]; then
                        echo "$summary"
                    else
                        printf "fuzz: %-12s stopped pid=%s\n" "$t" "$pid"
                    fi
                fi
                rm -f "$pid_file"
            fi
        done
        ;;
    repro)
        repro_t="${1:?usage: fuzz_run.sh repro <target> <file>}"
        repro_f="${2:?usage: fuzz_run.sh repro <target> <file>}"
        mk_all
        FUZZ_TARGET="$repro_t" "$BIN_DIR/$repro_t" "$repro_f"
        ;;
    *)
        echo "usage: fuzz_run.sh <build|run|start|status|stop|repro>" >&2
        exit 2
        ;;
esac

## end