#!/bin/sh
## qemu_run.sh
## last updated: 13/12/2026
set -eu
mode="${1:-bios}"
accel_req="${QEMU_ACCEL:-auto}"

win_qemu=""
for cand in \
    "/mnt/c/Tools/MYSYS2/ucrt64/bin/qemu-system-x86_64.exe" \
    "/ucrt64/bin/qemu-system-x86_64.exe" \
    "C:/Tools/MYSYS2/ucrt64/bin/qemu-system-x86_64.exe" \
    "/mnt/c/Program Files/qemu/qemu-system-x86_64.exe" \
    "/c/Program Files/qemu/qemu-system-x86_64.exe"
do
    if [ -x "$cand" ] || [ -f "$cand" ]; then
        win_qemu="$cand"
        break
    fi
done
if [ -z "$win_qemu" ] && command -v qemu-system-x86_64.exe >/dev/null 2>&1; then
    win_qemu="$(command -v qemu-system-x86_64.exe)"
fi
is_windows_env() {
    case "$(uname -s 2>/dev/null || echo unknown)" in
        MINGW*|MSYS*|CYGWIN*) return 0 ;;
    esac
    [ "${OS:-}" = "Windows_NT" ]
}
is_wsl_env() {
    [ -e /proc/sys/fs/binfmt_misc/WSLInterop ] && return 0
    [ -r /proc/version ] && grep -qi microsoft /proc/version && return 0
    return 1
}
to_host_path() {
    p="$1"
    if [ "$use_win_bin" -eq 1 ]; then
        if command -v wslpath >/dev/null 2>&1; then
            wslpath -w "$p"
            return
        elif command -v cygpath >/dev/null 2>&1; then
            cygpath -m "$p"
            return
        fi
    fi
    printf '%s\n' "$p"
}
use_win_bin=0
qemu_bin=""
accel_flags=""
case "$accel_req" in
    kvm)
        qemu_bin="${QEMU_BIN:-qemu-system-x86_64}"
        accel_flags="-accel kvm -cpu host"
        ;;
    whpx)
        if [ -n "$win_qemu" ]; then
            qemu_bin="$win_qemu"
            use_win_bin=1
        else
            qemu_bin="${QEMU_BIN:-qemu-system-x86_64}"
        fi
        accel_flags="-accel whpx"
        ;;
    tcg|noaccel|none)
        qemu_bin="${QEMU_BIN:-qemu-system-x86_64}"
        if ! command -v "$qemu_bin" >/dev/null 2>&1 && [ -n "$win_qemu" ]; then
            qemu_bin="$win_qemu"
            use_win_bin=1
        fi
        accel_flags="-accel tcg,thread=multi"
        ;;
    auto|*)
        if is_windows_env; then
            if [ -n "$win_qemu" ]; then
                qemu_bin="$win_qemu"
                use_win_bin=1
                accel_flags="-accel whpx"
            else
                qemu_bin="${QEMU_BIN:-qemu-system-x86_64}"
                accel_flags="-accel tcg,thread=multi"
            fi
        elif [ -r /dev/kvm ]; then
            qemu_bin="${QEMU_BIN:-qemu-system-x86_64}"
            accel_flags="-accel kvm -cpu host"
        elif is_wsl_env && [ -n "$win_qemu" ]; then
            qemu_bin="$win_qemu"
            use_win_bin=1
            accel_flags="-accel whpx"
        else
            qemu_bin="${QEMU_BIN:-qemu-system-x86_64}"
            accel_flags="-accel tcg,thread=multi"
        fi
        ;;
esac
run_qemu_serial() {
    win_py=""
    if [ "$use_win_bin" -eq 1 ]; then
        if is_windows_env; then
            if command -v python3 >/dev/null 2>&1; then
                win_py="$(command -v python3)"
            elif command -v python >/dev/null 2>&1; then
                win_py="$(command -v python)"
            fi
        else
            if command -v python.exe >/dev/null 2>&1; then
                win_py="$(command -v python.exe)"
            elif [ -x "/mnt/c/Tools/MYSYS2/ucrt64/bin/python.exe" ]; then
                win_py="/mnt/c/Tools/MYSYS2/ucrt64/bin/python.exe"
            fi
        fi
    fi
    if [ "$use_win_bin" -eq 1 ] && [ -n "$win_py" ] && [ -r mk/win_serial_bridge.py ]; then
        qbin_host="$(to_host_path "$1")"
        shift
        bridge_host="$(to_host_path mk/win_serial_bridge.py)"
        if ! is_windows_env && command -v python3 >/dev/null 2>&1; then
            exec python3 mk/win_serial_bridge.py --wsl-relay "$win_py" "$bridge_host" "$qbin_host" "$@"
        fi
        exec "$win_py" "$bridge_host" "$qbin_host" "$@"
    fi
    exec "$@"
}
smp_cores="${QEMU_SMP:-4}"
mem_size="${QEMU_MEM:-1024M}"
storage_mode="${QEMU_STORAGE:-ide}"
net_flags="-netdev user,id=n1,hostfwd=tcp::2323-:23,hostfwd=tcp::2222-:22 -device e1000,netdev=n1 -device virtio-rng-pci"
case "$storage_mode" in
    virtio)
        bios_disk_flags="-drive format=raw,file=$(to_host_path os.bin) -drive format=raw,file=$(to_host_path rootfs.ext2),if=none,id=vd0 -device virtio-blk-pci,drive=vd0 -drive format=raw,file=$(to_host_path fat32.img),if=none,id=vd1 -device virtio-blk-pci,drive=vd1"
        ;;
    ahci)
        bios_disk_flags="-drive format=raw,file=$(to_host_path os.bin) -device ahci,id=ahci -drive format=raw,file=$(to_host_path rootfs.ext2),if=none,id=d0 -device ide-hd,drive=d0,bus=ahci.0 -drive format=raw,file=$(to_host_path fat32.img),if=none,id=d1 -device ide-hd,drive=d1,bus=ahci.1"
        ;;
    ide|*)
        bios_disk_flags="-drive format=raw,file=$(to_host_path os.bin) -drive format=raw,file=$(to_host_path rootfs.ext2),index=1 -drive format=raw,file=$(to_host_path fat32.img),index=2"
        ;;
esac
case "$mode" in
    bios)
        run_qemu_serial "$qemu_bin" $accel_flags -nographic -m "$mem_size" -smp "$smp_cores" \
            $bios_disk_flags \
            -no-reboot -serial mon:stdio $net_flags
        ;;
    uefi)
        ovmf="${OVMF_FW:-/usr/share/ovmf/OVMF.fd}"
        if [ "$use_win_bin" -eq 1 ] && [ ! -r "$ovmf" ] && [ -r /usr/share/ovmf/OVMF.fd ]; then
            ovmf="/usr/share/ovmf/OVMF.fd"
        fi
        run_qemu_serial "$qemu_bin" $accel_flags -nographic -m "$mem_size" -smp "$smp_cores" \
            -bios "$(to_host_path "$ovmf")" \
            -drive "format=raw,file=$(to_host_path uefi.img),if=none,id=d0" \
            -device ahci,id=ahci -device ide-hd,drive=d0,bus=ahci.0 \
            -no-reboot -serial mon:stdio $net_flags
        ;;
    vga)
        exec "$qemu_bin" $accel_flags -vga std -m "$mem_size" -smp "$smp_cores" \
            -drive "format=raw,file=$(to_host_path os.bin)" \
            -drive "format=raw,file=$(to_host_path rootfs.ext2),index=1" \
            -drive "format=raw,file=$(to_host_path fat32.img),index=2" \
            -no-reboot -serial mon:stdio $net_flags
        ;;
    debug)
        exec "$qemu_bin" -accel tcg,thread=multi -nographic -d int,cpu_reset -m "$mem_size" -smp "$smp_cores" \
            -drive "format=raw,file=$(to_host_path os.bin)" \
            -drive "format=raw,file=$(to_host_path rootfs.ext2),index=1" \
            -drive "format=raw,file=$(to_host_path fat32.img),index=2" \
            -no-reboot -serial mon:stdio $net_flags 2>qemu_debug.log
        ;;
    *)
        echo "usage: qemu_run.sh <bios|uefi|vga|debug>" >&2
        exit 2
        ;;
esac

## end