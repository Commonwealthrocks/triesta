// sys_misc.c
// last updated: 14/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "dlib/ini.h"
#include "crypto/random.h"
#include "drivers/terminal.h"
#include "drivers/video.h"
#include "core/io.h"
#include "core/task.h"
#include "core/serial.h"
#include "core/panic.h"
#include "mm/pmm.h"
#include "mm/shm.h"
#include "fs/vfs.h"
#include "dlib/string.h"
#include "version.h"
extern volatile u64 timer_ticks__;
static char os_hostname__[65] = TRIESTA_DEFAULT_HOSTNAME;
u64 sys_print_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    const char *user_str = (const char *)arg1;
    if (!user_str)
        return (u64)-err_fault;
    char kbuf[512];
    isize slen = uaccess__str_from_user(kbuf, user_str, sizeof(kbuf));
    if (slen < 0)
        return (u64)slen;
    int bg_rc = console__check_bg_write();
    if (bg_rc < 0)
        return (u64)bg_rc;
    console__wait_unpaused();
    term__print(kbuf);
    return 0;
}
u64 sys_getrandom_handler(u64 buf_ptr, u64 len, u64 flags)
{
    if (flags & ~0x7ULL)
        return (u64)-err_inval;
    if (len > 16ULL * 1024ULL * 1024ULL)
        return (u64)-err_inval;
    u8 *user_buf = (u8 *)buf_ptr;
    if (!user_buf)
        return (u64)-err_fault;
    if (len == 0)
        return 0;
    u8 kbuf[1024];
    u64 total = 0;
    while (total < len)
    {
        u64 chunk = len - total;
        if (chunk > sizeof(kbuf))
            chunk = sizeof(kbuf);
        csprng__fetch_bytes(kbuf, chunk);
        if (uaccess__to_user(user_buf + total, kbuf, chunk) != 0)
        {
            volatile u8 *vk = kbuf;
            for (u64 i = 0; i < sizeof(kbuf); i++)
                vk[i] = 0;
            return total > 0 ? total : (u64)-err_fault;
        }
        total += chunk;
    }
    volatile u8 *vk = kbuf;
    for (u64 i = 0; i < sizeof(kbuf); i++)
        vk[i] = 0;
    return len;
}
u64 sys_yield_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    task__yield();
    return 0;
}
u64 sys_sysinfo_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    u32 *user_info = (u32 *)arg1;
    if (!user_info)
        return (u64)-err_fault;
    u32 kinfo[5];
    kinfo[0] = (u32)(timer_ticks__ * 4ULL);
    kinfo[1] = (u32)(pmm__fetch_total_mem() / 1024ULL / 1024ULL);
    u64 tot_pg = pmm__fetch_total_pages();
    u64 used_pg = pmm__fetch_used_pages();
    u64 free_pg = (tot_pg > used_pg) ? (tot_pg - used_pg) : 0ULL;
    kinfo[2] = (u32)(free_pg * 4096ULL / 1024ULL / 1024ULL);
    kinfo[3] = 0;
    struct vfs_mount *root = vfs__fetch_root_mount();
    if (root && root->ops_ && root->ops_->name_)
    {
        if (strcmp(root->ops_->name_, "ext2") == 0)
            kinfo[3] = 2;
        else if (strcmp(root->ops_->name_, "ext4") == 0)
            kinfo[3] = 4;
        else if (strcmp(root->ops_->name_, "fat32") == 0)
            kinfo[3] = 1;
    }
    u64 cr4_val = 0;
    __asm__ __volatile__("mov %%cr4, %0" : "=r"(cr4_val));
    u32 sec_flags = 0;
    if (cr4_val & (1ULL << 20))
        sec_flags |= 1U;
    u32 efer_lo = 0, efer_hi = 0;
    __asm__ __volatile__("rdmsr" : "=a"(efer_lo), "=d"(efer_hi) : "c"(0xC0000080U));
    if (efer_lo & (1U << 11))
        sec_flags |= 2U;
    if (cr4_val & (1ULL << 21))
        sec_flags |= 4U;
    kinfo[4] = sec_flags;
    if (uaccess__to_user(user_info, kinfo, 5 * sizeof(u32)) == 0)
        return 0;
    if (uaccess__to_user(user_info, kinfo, 4 * sizeof(u32)) == 0)
        return 0;
    return (u64)-err_fault;
}
u64 sys_shm_create_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    return (u64)mk_shm(arg1);
}
u64 sys_shm_map_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    return (u64)shm__map((int)arg1);
}
u64 sys_shm_destroy_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    return (u64)rm_shm((int)arg1);
}
u64 sys_poweroff_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        return (u64)-err_acces;
    vfs__sync();
    if (arg1 == 1)
    {
        serial__puts("\nkernel: rebooting via ACPI/8042 reset...\n");
        extern bool acpi__reboot(void);
        acpi__reboot();
        kern__reboot();
    }
    serial__puts("\nkernel: powering off via ACPI...\n");
    extern bool acpi__shutdown(void);
    acpi__shutdown();
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    outb(0x501, 0);
    __asm__ __volatile__("cli");
    while (1)
        __asm__ __volatile__("hlt");
    return 0;
}
const char *kernel__fetch_hostname(void)
{
    return os_hostname__;
}
void kernel__set_hostname(const char *name)
{
    if (!name || !name[0])
        return;
    strncpy(os_hostname__, name, sizeof(os_hostname__) - 1);
    os_hostname__[sizeof(os_hostname__) - 1] = '\0';
}
static int sys_ini_cb(void *ctx, int line, const char *sec, const char *key, const char *val, struct ini_diag *diag)
{
    (void)ctx;
    (void)line;
    (void)diag;
    if (ini__case_eq(sec, "System") && ini__case_eq(key, "hostname") && val[0] && strlen(val) < sizeof(os_hostname__))
    {
        strncpy(os_hostname__, val, sizeof(os_hostname__) - 1);
        os_hostname__[sizeof(os_hostname__) - 1] = '\0';
    }
    return 0;
}
void kernel__init_os_info(void)
{
    extern void sys_time__init(void);
    int fd = vfs__open("/System/Configuration/system.ini", 0);
    if (fd >= 0)
    {
        char buf[1024];
        int n = vfs__read(fd, (u8 *)buf, (int)sizeof(buf) - 1);
        vfs__close(fd);
        if (n > 0)
        {
            buf[n] = '\0';
            ini__parse(buf, false, sys_ini_cb, 0, 0);
        }
    }
    sys_time__init();
}
u64 sys_uname_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct utsname_abi
    {
        char sysname_[65];
        char nodename_[65];
        char release_[65];
        char version_[65];
        char machine_[65];
    };
    struct utsname_abi *dst = (struct utsname_abi *)arg1;
    if (!dst)
        return (u64)-err_fault;
    struct utsname_abi kbuf;
    memset(&kbuf, 0, sizeof(kbuf));
    strncpy(kbuf.sysname_, _OS_NAME, 64);
    strncpy(kbuf.nodename_, kernel__fetch_hostname(), 64);
    strncpy(kbuf.release_, KERNEL_REL, 64);
    strncpy(kbuf.version_, TRIESTA_BUILD_STRING, 64);
    strncpy(kbuf.machine_, TRIESTA_ARCH, 64);
    if (uaccess__to_user(dst, &kbuf, sizeof(kbuf)) != 0)
        return (u64)-err_fault;
    return 0;
}
static bool is_mnt_opt_eq(const char *a, const char *b)
{
    while (*a && *b)
    {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z')
            ca += 32;
        if (cb >= 'A' && cb <= 'Z')
            cb += 32;
        if (ca != cb)
            return false;
    }
    return *a == '\0' && *b == '\0';
}
static int parse_mount_spec(const char *spec, char *out_fstype, usize fs_cap, u32 *out_flags)
{
    if (!out_fstype || fs_cap < 2 || !out_flags)
        return -err_inval;
    out_fstype[0] = '\0';
    *out_flags = 0;
    if (!spec || !spec[0])
        return 0;
    const char *p = spec;
    usize fl = 0;
    while (*p && *p != ',' && fl + 1 < fs_cap)
        out_fstype[fl++] = *p++;
    if (*p != '\0' && *p != ',')
        return -err_inval;
    out_fstype[fl] = '\0';
    while (*p == ',')
    {
        p++;
        char tok[32];
        usize tl = 0;
        while (*p && *p != ',' && tl + 1 < sizeof(tok))
            tok[tl++] = *p++;
        if (*p != '\0' && *p != ',')
            return -err_inval;
        tok[tl] = '\0';
        if (!tok[0])
            continue;
        if (is_mnt_opt_eq(tok, "ro"))
            *out_flags |= MNT_RDONLY;
        else if (is_mnt_opt_eq(tok, "rw"))
            *out_flags &= ~MNT_RDONLY;
        else if (is_mnt_opt_eq(tok, "nosuid"))
            *out_flags |= MNT_NOSUID;
        else if (is_mnt_opt_eq(tok, "suid"))
            *out_flags &= ~MNT_NOSUID;
        else if (is_mnt_opt_eq(tok, "noexec"))
            *out_flags |= MNT_NOEXEC;
        else if (is_mnt_opt_eq(tok, "exec"))
            *out_flags &= ~MNT_NOEXEC;
        else if (is_mnt_opt_eq(tok, "nodev"))
            *out_flags |= MNT_NODEV;
        else if (is_mnt_opt_eq(tok, "dev"))
            *out_flags &= ~MNT_NODEV;
        else if (is_mnt_opt_eq(tok, "remount"))
            *out_flags |= MNT_REMOUNT;
        else
            return -err_inval;
    }
    return 0;
}
u64 sys_mount_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        return (u64)-err_perm;
    char dev[64];
    char target[256];
    char spec[128];
    isize dlen = uaccess__str_from_user(dev, (const char *)arg1, sizeof(dev));
    if (dlen < 0)
        return (u64)dlen;
    isize tlen = uaccess__str_from_user(target, (const char *)arg2, sizeof(target));
    if (tlen < 0)
        return (u64)tlen;
    spec[0] = '\0';
    if (arg3 != 0)
    {
        isize flen = uaccess__str_from_user(spec, (const char *)arg3, sizeof(spec));
        if (flen < 0)
            return (u64)flen;
    }
    char fstype[32];
    u32 mnt_flags = 0;
    int prc = parse_mount_spec(spec, fstype, sizeof(fstype), &mnt_flags);
    if (prc != 0)
        return (u64)prc;
    return (u64)vfs__mount_blkdev_ex(dev, target, fstype, mnt_flags);
}
u64 sys_umount_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        return (u64)-err_perm;
    char target[256];
    isize tlen = uaccess__str_from_user(target, (const char *)arg1, sizeof(target));
    if (tlen < 0)
        return (u64)tlen;
    return (u64)vfs__unmount(target);
}

// end