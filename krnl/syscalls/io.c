// io.c
// last updated: 17/11/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "security/sandbox.h"
#include "fs/vfs.h"
#include "fs/pipe.h"
#include "core/serial.h"
#include "mm/heap.h"
#include "drivers/keyboard.h"
#include "drivers/terminal.h"
#include "drivers/video.h"
#include "core/task.h"
#include "dlib/string.h"
static u8 canon_buf__[1024];
static int canon_len__ = 0;
static int canon_pos__ = 0;
static bool is_canon_ready__ = false;
u64 sys_open_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    int flags = (int)arg2;
    int mode = (int)arg3;
    if (!is_open_pledge_ok(cur_task, flags))
    {
        if (cur_task && cur_task->state_ == _task_dead)
        {
            vmm__set_pml4(kern_pml4__);
            smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
            while (1)
                __asm__ __volatile__("sti\n\thlt\n\tcli");
        }
        return (u64)-err_perm;
    }
    u32 req_perms = UNVEIL_READ;
    if (flags & (O_WRONLY | O_RDWR))
        req_perms |= UNVEIL_WRITE;
    if (flags & 0x0040)
        req_perms |= UNVEIL_CREATE;
    if (!is_unveil_ok(cur_task, kpath, req_perms))
        return (u64)-err_acces;
    if (flags & 0x0040)
    {
        int creation_mode = (mode & 0777);
        if (creation_mode == 0)
            creation_mode = 0666;
        u32 um = (cur_task && cur_task->is_ring3_) ? (cur_task->umask_ & 0777U) : 022U;
        creation_mode &= (int)(~um & 0777U);
        flags = (flags & ~0x3FF00000) | 0x20000000 | ((creation_mode & 0777) << 20);
    }
    return (u64)vfs__open(kpath, flags);
}
u64 sys_pipe_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    void *user_fds = (void *)arg1;
    if (!user_fds)
        return (u64)-err_fault;
    int kfds[2];
    int res = mk_pipe(kfds);
    if (res < 0)
        return (u64)res;
    if (uaccess__to_user(user_fds, kfds, sizeof(kfds)) != 0)
    {
        vfs__close(kfds[0]);
        vfs__close(kfds[1]);
        return (u64)-err_fault;
    }
    return 0;
}
static u64 handle_tty_read(u8 *user_buf, int count)
{
    int read_count = 0;
    bool is_raw = is_console_raw();
    int vmin = console__fetch_vmin();
    int vtime = console__fetch_vtime();
    if (is_raw && vmin == 0 && vtime == 0)
    {
        u8 ktty[256];
        int limit = count < (int)sizeof(ktty) ? count : (int)sizeof(ktty);
        while (read_count < limit)
        {
            char c = kbd__fetch_char();
            if (!c)
                break;
            ktty[read_count++] = (u8)c;
        }
        if (read_count > 0 && uaccess__to_user(user_buf, ktty, (u64)read_count) != 0)
            return (u64)-err_fault;
        return (u64)read_count;
    }
    if (is_raw && vmin == 0 && vtime > 0)
    {
        extern volatile u64 timer_ticks__;
        u64 timeout_ticks = (u64)vtime * 25ULL;
        u64 start_tick = timer_ticks__;
        u8 ktty[256];
        int limit = count < (int)sizeof(ktty) ? count : (int)sizeof(ktty);
        while (read_count < limit)
        {
            char c = kbd__fetch_char();
            if (c)
            {
                ktty[read_count++] = (u8)c;
                while (read_count < limit)
                {
                    char next_c = kbd__fetch_char();
                    if (!next_c)
                        break;
                    ktty[read_count++] = (u8)next_c;
                }
                break;
            }
            if (timer_ticks__ - start_tick >= timeout_ticks)
                break;
            __asm__ __volatile__("sti");
            for (volatile int spin = 0; spin < 250; spin++)
                __asm__ __volatile__("pause");
            __asm__ __volatile__("cli");
        }
        if (read_count > 0 && uaccess__to_user(user_buf, ktty, (u64)read_count) != 0)
            return (u64)-err_fault;
        return (u64)read_count;
    }
    if (!is_raw)
    {
        if (!is_canon_ready__)
        {
            bool do_echo = is_console_echo();
            bool do_icrnl = is_console_icrnl();
            canon_len__ = 0;
            canon_pos__ = 0;
            while (1)
            {
                u8 uc = (u8)kbd__fetch_char_block();
                if (uc == '\b' || uc == 127)
                {
                    if (canon_len__ > 0)
                    {
                        canon_len__--;
                        if (do_echo)
                            term__print("\b \b");
                    }
                }
                else if (uc == 21)
                {
                    while (canon_len__ > 0)
                    {
                        canon_len__--;
                        if (do_echo)
                            term__print("\b \b");
                    }
                }
                else if (uc == 23)
                {
                    while (canon_len__ > 0 &&
                           (canon_buf__[canon_len__ - 1] == ' ' ||
                            canon_buf__[canon_len__ - 1] == '\t'))
                    {
                        canon_len__--;
                        if (do_echo)
                            term__print("\b \b");
                    }
                    while (canon_len__ > 0 &&
                           canon_buf__[canon_len__ - 1] != ' ' &&
                           canon_buf__[canon_len__ - 1] != '\t')
                    {
                        canon_len__--;
                        if (do_echo)
                            term__print("\b \b");
                    }
                }
                else if (uc == 4)
                {
                    is_canon_ready__ = true;
                    break;
                }
                else if (uc == '\n' || (uc == '\r' && do_icrnl))
                {
                    if (canon_len__ < (int)sizeof(canon_buf__))
                        canon_buf__[canon_len__++] = '\n';
                    if (do_echo)
                        term__print_char('\n');
                    is_canon_ready__ = true;
                    break;
                }
                else if (canon_len__ < (int)sizeof(canon_buf__) - 1)
                {
                    canon_buf__[canon_len__++] = uc;
                    if (do_echo)
                    {
                        if (uc >= 32 || uc == '\t')
                            term__print_char((char)uc);
                    }
                }
            }
        }
        int avail = canon_len__ - canon_pos__;
        if (avail > 0)
        {
            int to_copy = avail < count ? avail : count;
            if (uaccess__to_user(user_buf, canon_buf__ + canon_pos__, (u64)to_copy) != 0)
                return (u64)-err_fault;
            canon_pos__ += to_copy;
            read_count = to_copy;
        }
        if (canon_pos__ >= canon_len__)
        {
            canon_len__ = 0;
            canon_pos__ = 0;
            is_canon_ready__ = false;
        }
        return (u64)read_count;
    }
    u8 ktty[256];
    int limit = count < (int)sizeof(ktty) ? count : (int)sizeof(ktty);
    ktty[read_count++] = (u8)kbd__fetch_char_block();
    while (read_count < limit)
    {
        char next_c = kbd__fetch_char();
        if (!next_c)
            break;
        ktty[read_count++] = (u8)next_c;
    }
    if (uaccess__to_user(user_buf, ktty, (u64)read_count) != 0)
        return (u64)-err_fault;
    return (u64)read_count;
}
u64 sys_read_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    u8 *buf = (u8 *)arg2;
    if (arg3 == 0 || arg3 > 16ULL * 1024ULL * 1024ULL)
        return (u64)-err_inval;
    int count = (int)arg3;
    if (!buf)
        return (u64)-err_fault;
    if (cur_task && cur_task->is_ring3_)
    {
        u64 *pml4 = (u64 *)cur_task->cr3_;
        if (!pml4 || !is_user_mem_ok(pml4, (u64)buf, (u64)count, true))
            return (u64)-err_fault;
    }
    if (fd == 0 && !is_vfs_redirected(0))
        return handle_tty_read(buf, count);
    int total = 0;
    u8 kbuf[4096];
    while (total < count)
    {
        int chunk = count - total;
        if (chunk > (int)sizeof(kbuf))
            chunk = (int)sizeof(kbuf);
        int res = vfs__read(fd, kbuf, chunk);
        if (res < 0)
            return total > 0 ? (u64)total : (u64)res;
        if (res == 0)
            break;
        if (uaccess__to_user(buf + total, kbuf, (u64)res) != 0)
            return total > 0 ? (u64)total : (u64)-err_fault;
        total += res;
        if (res < chunk)
            break;
    }
    return (u64)total;
}
u64 sys_write_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    const u8 *buf = (const u8 *)arg2;
    if (arg3 == 0 || arg3 > 16ULL * 1024ULL * 1024ULL)
        return (u64)-err_inval;
    int count = (int)arg3;
    if (!buf)
        return (u64)-err_fault;
    if (cur_task && cur_task->is_ring3_)
    {
        u64 *pml4 = (u64 *)cur_task->cr3_;
        if (!pml4 || !is_user_mem_ok(pml4, (u64)buf, (u64)count, false))
            return (u64)-err_fault;
    }
    if ((fd == 1 || fd == 2) && !is_vfs_redirected(fd))
    {
        int written = 0;
        char temp[1024];
        while (written < count)
        {
            int chunk = count - written;
            if (chunk > 1023)
                chunk = 1023;
            if (uaccess__from_user(temp, buf + written, (u64)chunk) != 0)
                return written > 0 ? (u64)written : (u64)-err_fault;
            if (count - written > 1023)
            {
                for (int b = chunk - 1; b >= chunk - 16 && b > 0; b--)
                {
                    if (temp[b] == '\033')
                    {
                        chunk = b;
                        break;
                    }
                }
            }
            temp[chunk] = '\0';
            term__print(temp);
            written += chunk;
        }
        if (!(is_serial_console() && is_console_raw()))
            video__flush();
        return (u64)count;
    }
    int total = 0;
    u8 kbuf[4096];
    while (total < count)
    {
        int chunk = count - total;
        if (chunk > (int)sizeof(kbuf))
            chunk = (int)sizeof(kbuf);
        if (uaccess__from_user(kbuf, buf + total, (u64)chunk) != 0)
            return total > 0 ? (u64)total : (u64)-err_fault;
        int res = vfs__write(fd, kbuf, chunk);
        if (res < 0)
            return total > 0 ? (u64)total : (u64)res;
        total += res;
        if (res < chunk)
            break;
    }
    return (u64)total;
}
u64 sys_close_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    int fd = (int)arg1;
    if (fd < 0 || fd >= MAX_FD)
        return (u64)-err_badf;
    vfs__close(fd);
    return 0;
}
u64 sys_dup2_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int oldfd = (int)arg1;
    int newfd = (int)arg2;
    if (newfd < 0 || newfd >= MAX_FD)
        return (u64)-err_badf;
    return (u64)vfs__dup2(oldfd, newfd);
}
u64 sys_readdir_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    struct vfs_dirent *entries = (struct vfs_dirent *)arg2;
    int max_entries = (int)arg3;
    if (!entries)
        return (u64)-err_fault;
    if (max_entries <= 0 || max_entries > 1024)
        return (u64)-err_inval;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_READ))
        return (u64)-err_acces;
    struct vfs_dirent *kentries = (struct vfs_dirent *)malloc_kern(
        sizeof(struct vfs_dirent) * (u64)max_entries);
    if (!kentries)
        return (u64)-err_nomem;
    int res = vfs__readdir(kpath, kentries, max_entries);
    if (res > 0)
    {
        if (uaccess__to_user(entries, kentries, sizeof(struct vfs_dirent) * (u64)res) != 0)
        {
            mfree_kern(kentries);
            return (u64)-err_fault;
        }
    }
    mfree_kern(kentries);
    return (u64)res;
}
u64 sys_chdir_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_READ))
        return (u64)-err_acces;
    return (u64)vfs__chdir(kpath);
}
u64 sys_getcwd_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    void *user_buf = (void *)arg1;
    int size = (int)arg2;
    if (!user_buf || size <= 0)
        return (u64)-err_inval;
    char kbuf[256];
    vfs__getcwd_win(kbuf, (int)sizeof(kbuf));
    int len = (int)strlen(kbuf) + 1;
    if (len > size)
        len = size;
    if (uaccess__to_user(user_buf, kbuf, (u64)len) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_mkdir_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    u32 mode = (u32)(arg2 & 0777ULL);
    if (mode == 0)
        mode = 0777U;
    return (u64)vfs__mkdir_mode(kpath, mode);
}
u64 sys_unlink_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__unlink(kpath);
}
u64 sys_rename_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char kold[256];
    char knew[256];
    if (uaccess__str_from_user(kold, (const char *)arg1, sizeof(kold)) < 0 ||
        uaccess__str_from_user(knew, (const char *)arg2, sizeof(knew)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kold, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    if (!is_unveil_ok(cur_task, knew, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__rename(kold, knew);
}
u64 sys_stat_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    void *user_st = (void *)arg2;
    if (!user_st)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_READ))
        return (u64)-err_acces;
    struct stat kst;
    int res = vfs__stat(kpath, &kst);
    if (res < 0)
        return (u64)res;
    if (uaccess__to_user(user_st, &kst, sizeof(struct stat)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_getargs_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    void *user_buf = (void *)arg1;
    int size = (int)arg2;
    if (!user_buf || size <= 0)
        return (u64)-err_inval;
    int len = (int)strlen(cur_task->cmdline_) + 1;
    if (len > size)
        len = size;
    if (uaccess__to_user(user_buf, cur_task->cmdline_, (u64)len) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_isatty_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    int fd = (int)arg1;
    if (fd < 0 || fd >= MAX_FD)
        return 0;
    struct vfs_node **fds = vfs__fetch_cur_fds();
    if (fds && fds[fd] && fds[fd]->is_pty_ == 2)
        return 1;
    if (fd == 0 || fd == 1 || fd == 2)
        return is_vfs_redirected(fd) ? 0ULL : 1ULL;
    return 0;
}
u64 sys_chmod_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__chmod(kpath, (u32)arg2);
}
u64 sys_chown_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__chown(kpath, (u32)arg2, (u32)arg3);
}
u64 sys_fchown_handler(u64 arg1, u64 arg2, u64 arg3)
{
    return (u64)vfs__fchown((int)arg1, (u32)arg2, (u32)arg3);
}
u64 sys_ioctl_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    u64 req = arg2;
    void *arg = (void *)arg3;
    if (fd < 0 || fd >= MAX_FD)
        return (u64)-err_badf;
    u64 arg_size = 64;
    if (req >= 0x5401ULL && req <= 0x5404ULL)
        arg_size = 48;
    else if (req == 0x5413ULL || req == 0x5414ULL)
        arg_size = 8;
    else if (req == 0x540FULL || req == 0x5410ULL || req == 0x541BULL)
        arg_size = 4;
    u8 karg[64];
    memset(karg, 0, sizeof(karg));
    if (arg)
    {
        if (uaccess__from_user(karg, arg, arg_size) != 0)
            return (u64)-err_fault;
    }
    if (fd == 0 && !is_vfs_redirected(0) && req == 0x5404ULL)
    {
        canon_len__ = 0;
        canon_pos__ = 0;
        is_canon_ready__ = false;
        while (kbd__fetch_char() != 0)
        {
        }
    }
    int res = vfs__ioctl(fd, req, arg ? (void *)karg : 0);
    if (res >= 0 && arg)
    {
        if (req == 0x5401ULL || req == 0x5413ULL ||
            req == 0x540FULL || req == 0x541BULL)
        {
            if (uaccess__to_user(arg, karg, arg_size) != 0)
                return (u64)-err_fault;
        }
    }
    return (u64)res;
}
u64 sys_access_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_READ))
        return (u64)-err_acces;
    return (u64)vfs__access(kpath, (int)arg2);
}
u64 sys_lseek_handler(u64 arg1, u64 arg2, u64 arg3)
{
    return (u64)vfs__seek2((int)arg1, (i64)arg2, (int)arg3);
}
u64 sys_fstat_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int fd = (int)arg1;
    void *user_st = (void *)arg2;
    if (!user_st)
        return (u64)-err_fault;
    struct stat kst;
    int res = vfs__fstat(fd, &kst);
    if (res < 0)
        return (u64)res;
    if (uaccess__to_user(user_st, &kst, sizeof(struct stat)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_dup_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    return (u64)vfs__dup_min((int)arg1, 3, 0);
}
u64 sys_fcntl_handler(u64 arg1, u64 arg2, u64 arg3)
{
    return (u64)vfs__fcntl((int)arg1, (int)arg2, (i64)arg3);
}
u64 sys_rmdir_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__rmdir(kpath);
}
u64 sys_ftruncate_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    return (u64)vfs__ftruncate((int)arg1, arg2);
}
u64 sys_sync_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    vfs__sync();
    return 0;
}
u64 sys_umask_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task)
        return 022ULL;
    u32 prev = cur_task->umask_ & 0777U;
    if (arg1 != ~0ULL)
        cur_task->umask_ = (u32)arg1 & 0777U;
    return (u64)prev;
}
u64 sys_fchmod_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    return (u64)vfs__fchmod((int)arg1, (u32)arg2);
}
u64 sys_chflags_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    int op = (int)arg2;
    if (op == CHFLAGS_GET)
    {
        if (!is_unveil_ok(cur_task, kpath, UNVEIL_READ))
            return (u64)-err_acces;
        if (!arg3)
            return (u64)-err_fault;
        u32 fl = 0;
        int res = vfs__getflags(kpath, &fl);
        if (res < 0)
            return (u64)res;
        if (uaccess__to_user((void *)arg3, &fl, sizeof(fl)) != 0)
            return (u64)-err_fault;
        return 0;
    }
    if (op == CHFLAGS_SET)
    {
        if (cur_task && cur_task->is_ring3_ &&
            cur_task->is_pledge_active_ &&
            !(cur_task->pledge_flags_ & PLEDGE_CONFIG))
            return (u64)-err_perm;
        if (!is_unveil_ok(cur_task, kpath, UNVEIL_WRITE))
            return (u64)-err_acces;
        return (u64)vfs__setflags(kpath, (u32)arg3);
    }
    return (u64)-err_inval;
}
struct triesta_utimbuf
{
    i64 actime_;
    i64 modtime_;
};
u64 sys_utime_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_WRITE))
        return (u64)-err_acces;
    u32 at = 0;
    u32 mt = 0;
    if (arg2)
    {
        struct triesta_utimbuf kt;
        if (uaccess__from_user(&kt, (const void *)arg2, sizeof(kt)) != 0)
            return (u64)-err_fault;
        at = (kt.actime_ > 0) ? (u32)kt.actime_ : 0U;
        mt = (kt.modtime_ > 0) ? (u32)kt.modtime_ : 0U;
    }
    return (u64)vfs__utime(kpath, at, mt);
}

// end