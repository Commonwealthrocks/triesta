// kernel.c
// last updated: 25/12/2026
#include "drivers/blkdev.h"
#include "drivers/video.h"
#include "mm/pmm.h"
#include "mm/heap.h"
#include "mm/vmm.h"
#include "fonts/tt.h"
#include "drivers/terminal.h"
#include "core/task.h"
#include "core/gdt.h"
#include "syscalls/syscall.h"
#include "core/serial.h"
#include "fs/vfs.h"
#include "fs/hwfs.h"
#include "dlib/string.h"
#include "version.h"
#include "exec/elf.h"
#include "net/net.h"
#include "crypto/random.h"
#include "posix/fcntl.h"
extern void idt__init(void);
static void kernel__refresh_entropy_seed(void)
{
    const char *seed_path = "/System/Configuration/random.seed";
    u8 seed[64];
    int rfd = vfs__open(seed_path, O_RDONLY);
    if (rfd >= 0)
    {
        int n = vfs__read(rfd, seed, (int)sizeof(seed));
        vfs__close(rfd);
        if (n > 0)
        {
            csprng__add_entropy(seed, (u32)n);
            serial__puts("kernel: mixed persistent entropy seed\n");
        }
    }
    csprng__reseed_now();
    csprng__fetch_bytes(seed, sizeof(seed));
    int wfd = vfs__open(seed_path, O_WRONLY | O_CREAT | O_TRUNC);
    if (wfd >= 0)
    {
        vfs__write(wfd, seed, (int)sizeof(seed));
        vfs__close(wfd);
        vfs__chmod(seed_path, 0600U);
    }
    volatile u8 *vs = seed;
    for (usize i = 0; i < sizeof(seed); i++)
        vs[i] = 0;
}
smp_spinlock_t serial_lock__ = 0;
bool has_serial_uart__ = false;
__attribute__((section(".text.entry"), no_stack_protector)) void kernel_main(void)
{
    extern u8 bss_start;
    extern u8 bss_end;
    memset(&bss_start, 0, (usize)(&bss_end - &bss_start));
    serial__init();
    serial__puts("\nkernel: COM1 serial logging initialized\n");
    gdt__init();
    idt__init();
    pmm__init();
    heap__init();
    vmm__init();
    video__init();
    bool has_early_term = false;
    if (is_video_active() && font__init(0))
    {
        term__init();
        has_early_term = true;
    }
    extern void cpu__init_features(void);
    cpu__init_features();
    extern int acpi__init(void);
    acpi__init();
    extern void hpet__init(void);
    hpet__init();
    extern void tsc__init(void);
    tsc__init();
    extern int apic__init(void);
    apic__init();
    extern void ioapic__init(void);
    ioapic__init();
    extern void smp__init(void);
    smp__init();
    extern void csprng__init(void);
    csprng__init();
    {
        extern u64 __stack_chk_guard;
        extern void csprng__fetch_bytes(void *buf, u64 len);
        u64 canary = 0;
        csprng__fetch_bytes(&canary, sizeof(canary));
        canary &= ~0xFFULL;
        if (canary != 0)
            __stack_chk_guard = canary;
    }
    term__print("kernel: OK\n");
    video__flush();
    syscall__init();
    extern void kbd__init(void);
    kbd__init();
    extern void pci__init_ecam(void);
    pci__init_ecam();
    extern void uacpi_bridge__init(void);
    uacpi_bridge__init();
    extern void pci__init(void);
    pci__init();
    extern void bcache__init(void);
    bcache__init();
    vfs__init();
    extern void loop__init(void);
    loop__init();
    extern void custody__init(void);
    custody__init();
    int fs_ok = -1;
    extern struct vfs_fs_ops ext4_fs_ops__;
    extern struct vfs_fs_ops ext2_fs_ops__;
    extern struct vfs_fs_ops fat32_fs_ops__;
    extern struct vfs_fs_ops proc_fs_ops__;
    extern struct vfs_fs_ops dev_fs_ops__;
    serial__puts("kernel: mounting rootfs...\n");
    // pass 0 -> GPT TRIESTA-ROOT partition; pass 1 -> non-ESP diskparts;
    // pass 2 -> slot 1 raw disk (BIOS fast path); pass 3 -> other raw disks
    for (int d = 0; d < BLKDEV_MAX && fs_ok != 0; d++)
    {
        const struct blk_dev *bd = blk__fetch_dev(d);
        if (bd && bd->is_part_ && bd->is_triesta_root_ && !bd->is_efi_esp_ &&
            (vfs__mount("/", d, &ext4_fs_ops__) == 0 || vfs__mount("/", d, &ext2_fs_ops__) == 0))
        {
            fs_ok = 0;
            serial__puts("kernel: mounted rootfs on / (");
            serial__puts(bd->name_);
            serial__puts(")\n");
        }
    }
    for (int d = 0; d < BLKDEV_MAX && fs_ok != 0; d++)
    {
        const struct blk_dev *bd = blk__fetch_dev(d);
        if (bd && bd->is_part_ && !bd->is_efi_esp_ &&
            (vfs__mount("/", d, &ext4_fs_ops__) == 0 || vfs__mount("/", d, &ext2_fs_ops__) == 0))
        {
            fs_ok = 0;
            serial__puts("kernel: mounted rootfs on / (");
            serial__puts(bd->name_);
            serial__puts(")\n");
        }
    }
    if (fs_ok != 0 && blk__fetch_dev(1) && !blk__fetch_dev(1)->is_efi_esp_ &&
        (vfs__mount("/", 1, &ext4_fs_ops__) == 0 || vfs__mount("/", 1, &ext2_fs_ops__) == 0))
    {
        fs_ok = 0;
        serial__puts("kernel: mounted rootfs on / (drive 1)\n");
    }
    for (int d = 0; d < BLKDEV_MAX && fs_ok != 0; d++)
    {
        const struct blk_dev *bd = blk__fetch_dev(d);
        if (bd && !bd->is_part_ && !bd->is_efi_esp_ &&
            (vfs__mount("/", d, &ext4_fs_ops__) == 0 || vfs__mount("/", d, &ext2_fs_ops__) == 0))
        {
            fs_ok = 0;
            serial__puts("kernel: mounted rootfs on / (");
            serial__puts(bd->name_);
            serial__puts(")\n");
        }
    }
    for (int d = 0; d < BLKDEV_MAX && fs_ok != 0; d++)
    {
        const struct blk_dev *bd = blk__fetch_dev(d);
        if (bd && !bd->is_efi_esp_ && vfs__mount("/", d, &fat32_fs_ops__) == 0)
        {
            fs_ok = 0;
            serial__puts("kernel: mounted FAT32 on / (");
            serial__puts(bd->name_);
            serial__puts(")\n");
        }
    }
    if (fs_ok != 0)
    {
        serial__puts("kernel: failed to mount /\n");
        term__print("kernel: failed to mount rootfs (/)\n");
        video__flush();
    }
    if (fs_ok == 0)
        vfs__bind_drive(vfs__fetch_root_mount(), "C:");
    vfs__mount("/System/Process", -1, &proc_fs_ops__);
    vfs__mount("/System/Drivers", -1, &dev_fs_ops__);
    vfs__mount("/System/Hardware", -1, &hw_fs_ops__);
    extern struct vfs_fs_ops drive_fs_ops__;
    vfs__mount("/System/Drives", -1, &drive_fs_ops__);
    extern struct vfs_fs_ops ipc_fs_ops__;
    vfs__mount("/System/IPC", -1, &ipc_fs_ops__);
    extern void pty__init(void);
    pty__init();
    extern struct vfs_fs_ops devpts_fs_ops__;
    vfs__mount("/System/Drivers/pts", -1, &devpts_fs_ops__);
    extern struct vfs_fs_ops ramfs_fs_ops__;
    vfs__mount("/tmp", -1, &ramfs_fs_ops__);
    vfs__mkdir_mode("/tmp/.shm", 01777U);
    vfs__chmod("/tmp/.shm", 01777U);
    extern void sound__init(void);
    sound__init();
    serial__puts("kernel: initializing terminal n' network...\n");
    if (fs_ok == 0)
    {
        kernel__refresh_entropy_seed();
        if (!has_early_term)
        {
            if (is_video_active() && font__init(0))
                term__init();
            else
                serial__puts("kernel: headless\n");
        }
        term__load_config("/System/Configuration/console.ini");
        kernel__init_os_info();
        extern void posix__init_policy(void);
        posix__init_policy();
        net__init_stack();
        serial__puts("kernel: loading init system (/System/asi.elf)...\n");
        term__print(_OS_NAME " [v" _TVER_STR "] (" EDITION_ ")\n");
        term__print("(C) 2026; all rights reserved.\n\n");
        struct task *t = elf__load_exec("/System/asi.elf", "/System/asi.elf");
        if (!t)
        {
            serial__puts("kernel: /System/asi.elf not found, trying /System/init.elf\n");
            t = elf__load_exec("/System/init.elf", "/System/init.elf");
        }
        if (!t)
        {
            serial__puts("kernel: /System/init.elf not found, falling back to /System/shell.elf\n");
            t = elf__load_exec("/System/shell.elf", "/System/shell.elf");
            if (!t)
            {
                serial__puts("kernel: failed to load /System/shell.elf\n");
                term__print("kernel: failed to load /System/asi.elf, /System/init.elf and /System/shell.elf\n");
            }
            else
            {
                serial__puts("kernel: successfully loaded fallback /System/shell.elf\n");
            }
        }
        else
        {
            t->is_tin_proc_ = true;
            serial__puts("kernel: successfully loaded init system as PID 1\n");
        }
        serial__puts("kernel: initializing scheduler...\n");
        sched__init();
    }
    else
    {
        serial__puts("kernel: fs_ok != 0\n");
        fill_rect(0, 0, 50, 50, 0x00FF0000);
    }
    video__flush();
    __asm__ __volatile__("sti");
    while (1)
        __asm__ __volatile__("hlt");
}

// end