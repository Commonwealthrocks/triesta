#!/bin/sh
## fuzz_run.sh
## last updated: 28/11/2026
set -eu
ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
FUZZ_DIR="$ROOT_DIR/fuzz"
OUT_DIR="${OBJ_DIR:-$ROOT_DIR/binary_files}/fuzz"
BIN_DIR="$OUT_DIR/bin"
CORPUS_DIR="$OUT_DIR/corpus"
CRASH_DIR="$OUT_DIR/crashes"
LOG_DIR="$OUT_DIR/logs"
PID_DIR="$OUT_DIR/pids"
TARGETS="fuzz_path fuzz_ini fuzz_net fuzz_elf fuzz_malloc"
FUZZ_RUNS="${FUZZ_RUNS:-2000000}"
FUZZ_REPORT_EVERY="${FUZZ_REPORT_EVERY:-500000}"
FUZZ_MAX_LEN="${FUZZ_MAX_LEN:-2048}"
CC_FUZZ="${CC_FUZZ:-clang}"
COMMON_FLAGS="-std=gnu17 -O1 -g -fno-omit-frame-pointer -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -Wall -Wextra -Wno-unused-parameter -Ifuzz -Ifuzz/include_shim -Ikrnl"
prep_dirs() {
    mkdir -p "$BIN_DIR" "$LOG_DIR" "$PID_DIR"
    for _dt in $TARGETS; do
        mkdir -p "$CORPUS_DIR/$_dt" "$CRASH_DIR/$_dt"
    done
    if [ ! -f "$CORPUS_DIR/fuzz_ini/posix.ini" ] && [ -f "$ROOT_DIR/base_fs/system/configuration/posix.ini" ]; then
        printf '\x01' > "$CORPUS_DIR/fuzz_ini/posix.ini"
        cat "$ROOT_DIR/base_fs/system/configuration/posix.ini" >> "$CORPUS_DIR/fuzz_ini/posix.ini"
    fi
    if [ ! -f "$CORPUS_DIR/fuzz_path/seed_win" ]; then
        printf '\x00\x0e/Users/CommonC:\\System\\Help' > "$CORPUS_DIR/fuzz_path/seed_win"
        printf '\x01\x06/mnt/c/C:/Users/../Users/Common' > "$CORPUS_DIR/fuzz_path/seed_slash_c"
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
}
run_one_fg() {
    t="$1"
    runs="$2"
    FUZZ_TARGET="$t" FUZZ_REPORT_EVERY="$FUZZ_REPORT_EVERY" \
        "$BIN_DIR/$t" \
        -verbosity=0 \
        -max_len="$FUZZ_MAX_LEN" \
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
            FUZZ_TARGET="$t" FUZZ_REPORT_EVERY="$FUZZ_REPORT_EVERY" \
                nohup "$BIN_DIR/$t" \
                -verbosity=0 \
                -max_len="$FUZZ_MAX_LEN" \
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