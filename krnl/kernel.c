// kernel.c
// last updated: 29/11/2026
#include "drivers/blkdev.h"
#include "drivers/video.h"
#include "fs/fat32.h"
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
#include "dlib/string.h"
#include "version.h"
#include "exec/elf.h"
#include "net/net.h"
extern void idt__init(void);
smp_spinlock_t serial_lock__ = 0;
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
    extern int apic__init(void);
    apic__init();
    extern void cpu__init_features(void);
    cpu__init_features();
    extern int acpi__init(void);
    acpi__init();
    extern void ioapic__init(void);
    ioapic__init();
    extern void smp__init(void);
    smp__init();
    extern void tsc__init(void);
    tsc__init();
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
    syscall__init();
    video__init();
    extern void kbd__init(void);
    kbd__init();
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
    extern struct vfs_fs_ops ext2_fs_ops__;
    extern struct vfs_fs_ops fat32_fs_ops__;
    extern struct vfs_fs_ops proc_fs_ops__;
    extern struct vfs_fs_ops dev_fs_ops__;
    extern struct vfs_fs_ops driver_fs_ops__;
    serial__puts("kernel: mounting rootfs...\n");
    if (vfs__mount("/", 1, &ext2_fs_ops__) == 0)
    {
        fs_ok = 0;
        serial__puts("kernel: mounted ext2 on / (drive 1)\n");
    }
    else
    {
        for (int pass = 0; pass < 2 && fs_ok != 0; pass++)
        {
            for (int d = 0; d < BLKDEV_MAX && fs_ok != 0; d++)
            {
                const struct blk_dev *bd = blk__fetch_dev(d);
                if (!bd || bd->is_part_ != (pass == 0))
                    continue;
                if (vfs__mount("/", d, &ext2_fs_ops__) == 0)
                {
                    fs_ok = 0;
                    serial__puts("kernel: mounted ext2 on / (");
                    serial__puts(bd->name_);
                    serial__puts(")\n");
                }
            }
        }
        if (fs_ok != 0 && vfs__mount("/", 1, &fat32_fs_ops__) == 0)
        {
            fs_ok = 0;
            serial__puts("kernel: mounted fat32 on /\n");
        }
        if (fs_ok != 0)
            serial__puts("kernel: failed to mount /\n");
    }
    if (fs_ok == 0)
        vfs__bind_drive(vfs__fetch_root_mount(), "C:");
    vfs__mount("/System/Process", 0, &proc_fs_ops__);
    vfs__mount("/proc", 0, &proc_fs_ops__);
    vfs__mount("/dev", 0, &dev_fs_ops__);
    vfs__mount("/System/Drivers", 0, &driver_fs_ops__);
    extern struct vfs_fs_ops drive_fs_ops__;
    vfs__mount("/System/Drives", 0, &drive_fs_ops__);
    extern struct vfs_fs_ops ipc_fs_ops__;
    vfs__mount("/System/IPC", 0, &ipc_fs_ops__);
    extern void pty__init(void);
    pty__init();
    extern struct vfs_fs_ops ramfs_fs_ops__;
    vfs__mount("/tmp", 0, &ramfs_fs_ops__);
    vfs__mount("/temp", 0, &ramfs_fs_ops__);
    extern struct vfs_fs_ops devpts_fs_ops__;
    vfs__mount("/dev/pts", 0, &devpts_fs_ops__);
    if (fs_ok == 0)
    {
        struct vfs_mount *root_m = vfs__fetch_root_mount();
        int root_drv = root_m ? root_m->drive_ : -1;
        for (int pass = 0; pass < 2; pass++)
        {
            for (int d = 0; d < BLKDEV_MAX; d++)
            {
                if (d == root_drv)
                    continue;
                const struct blk_dev *bd = blk__fetch_dev(d);
                if (!bd || bd->is_part_ != (pass == 0))
                    continue;
                if (pass == 1)
                {
                    bool has_child_part = false;
                    usize nlen = strlen(bd->name_);
                    for (int k = 0; k < BLKDEV_MAX; k++)
                    {
                        const struct blk_dev *cbd = blk__fetch_dev(k);
                        if (cbd && cbd->is_part_ && strncmp(cbd->name_, bd->name_, nlen) == 0 && cbd->name_[nlen] == 'p')
                        {
                            has_child_part = true;
                            break;
                        }
                    }
                    if (has_child_part)
                        continue;
                }
                if (vfs__mount_blkdev(bd->name_, "auto", "auto") == 0)
                {
                    serial__puts("kernel: auto mounted ");
                    serial__puts(bd->name_);
                    serial__puts("\n");
                }
            }
        }
    }
    extern void sound__init(void);
    sound__init();
    serial__puts("kernel: initializing terminal n' network...\n");
    if (fs_ok == 0)
    {
        if (font__init(0))
            term__init();
        else
            serial__puts("kernel: headless\n");
        kernel__init_os_info();
        extern void posix__init_policy(void);
        posix__init_policy();
        net__init();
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
    {
        video__flush();
        __asm__ __volatile__("hlt");
    }
}

// end