// devfs.c
// last updated: 29/11/2026
#include "devfs.h"
#include "posix/errno.h"
#include "posix/fcntl.h"
#include "posix/termios.h"
#include "core/io.h"
#include "core/task.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "drivers/keyboard.h"
#include "drivers/loop.h"
#include "drivers/pty.h"
#include "drivers/sound.h"
#include "drivers/terminal.h"
#include "drivers/video.h"
#include "mm/heap.h"
enum dev_type
{
    _dev_nul = 0,
    _dev_zero,
    _dev_con,
    _dev_com1,
    _dev_csprng,
    _dev_audio,
    _dev_clock,
    _dev_prn,
    _dev_log,
    _dev_loop
};
extern void rtc__fetch_info(u32 out_info[8]);
extern int sys_tz_offset__;
static inline void dev__ser_wait_empty(void)
{
    while ((inb(0x3F8 + 5) & 0x20) == 0)
        ;
}
static inline void dev__ser_write_byte(char c)
{
    dev__ser_wait_empty();
    outb(0x3F8, (u8)c);
}
static inline int dev__ser_rx_ready(void)
{
    return inb(0x3F8 + 5) & 1;
}
static inline char dev__ser_read_byte(void)
{
    while (dev__ser_rx_ready() == 0)
        ;
    return (char)inb(0x3F8);
}
static void dev__fmt_2d(char *dst, u32 val)
{
    dst[0] = (char)('0' + ((val / 10) % 10));
    dst[1] = (char)('0' + (val % 10));
}
static void dev__fmt_4d(char *dst, u32 val)
{
    dst[0] = (char)('0' + ((val / 1000) % 10));
    dst[1] = (char)('0' + ((val / 100) % 10));
    dst[2] = (char)('0' + ((val / 10) % 10));
    dst[3] = (char)('0' + (val % 10));
}
static int dev__strcasecmp(const char *s1, const char *s2)
{
    int i = 0;
    while (s1[i] != '\0' && s2[i] != '\0')
    {
        char c1 = s1[i];
        char c2 = s2[i];
        if (c1 >= 'A' && c1 <= 'Z')
            c1 += 32;
        if (c2 >= 'A' && c2 <= 'Z')
            c2 += 32;
        if (c1 != c2)
            return (u8)c1 - (u8)c2;
        i++;
    }
    char c1 = s1[i];
    char c2 = s2[i];
    if (c1 >= 'A' && c1 <= 'Z')
        c1 += 32;
    if (c2 >= 'A' && c2 <= 'Z')
        c2 += 32;
    return (u8)c1 - (u8)c2;
}
static int dev__read_str(const char *src, u64 off, u32 sz, u8 *out_buf)
{
    u32 len = (u32)strlen(src);
    if (off >= len)
        return 0;
    u32 to_copy = sz;
    if (off + to_copy > len)
        to_copy = len - (u32)off;
    memcpy(out_buf, src + off, to_copy);
    return (int)to_copy;
}
static int dev__node_read(struct vfs_node *node, u64 off, u32 sz, u8 *out_buf)
{
    if (!node || !out_buf || sz == 0)
        return -err_inval;
    enum dev_type type = (enum dev_type)(u64)node->ptr_;
    switch (type)
    {
    case _dev_nul:
        return 0;
    case _dev_zero:
        memset(out_buf, 0, sz);
        return (int)sz;
    case _dev_csprng:
        csprng__fetch_bytes(out_buf, sz);
        return (int)sz;
    case _dev_con:
        return console__tty_read(out_buf, sz, (node->flags_ & O_NONBLOCK) != 0);
    case _dev_com1:
    {
        u32 cnt = 0;
        while (cnt < sz && dev__ser_rx_ready())
            out_buf[cnt++] = (u8)dev__ser_read_byte();
        return (int)cnt;
    }
    case _dev_clock:
    {
        char time_str[64];
        u32 info[8] = {0};
        rtc__fetch_info(info);
        dev__fmt_4d(time_str, info[0]);
        time_str[4] = '-';
        dev__fmt_2d(time_str + 5, info[1]);
        time_str[7] = '-';
        dev__fmt_2d(time_str + 8, info[2]);
        time_str[10] = ' ';
        dev__fmt_2d(time_str + 11, info[3]);
        time_str[13] = ':';
        dev__fmt_2d(time_str + 14, info[4]);
        time_str[16] = ':';
        dev__fmt_2d(time_str + 17, info[5]);
        time_str[19] = '\n';
        time_str[20] = '\0';
        u32 len = 20;
        if (off >= len)
            return 0;
        u32 to_copy = sz;
        if (off + to_copy > len)
            to_copy = len - (u32)off;
        memcpy(out_buf, time_str + off, to_copy);
        return (int)to_copy;
    }
    case _dev_audio:
        return dev__read_str("audio: PC speaker (PIT Ch2) OK\n", off, sz, out_buf);
    case _dev_prn:
        return dev__read_str("prn: virtual line orinter OK\n", off, sz, out_buf);
    case _dev_log:
        return dev__read_str("log: kernel serial logger OK\n", off, sz, out_buf);
    case _dev_loop:
        return loop__read((int)(node->inode_ & 0xFF), off, out_buf, sz);
    default:
        return -err_inval;
    }
}
static int dev__node_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !buf || sz == 0)
        return 0;
    enum dev_type type = (enum dev_type)(u64)node->ptr_;
    switch (type)
    {
    case _dev_nul:
    case _dev_zero:
    case _dev_csprng:
        return (int)sz;
    case _dev_con:
    {
        char temp[256];
        u32 written = 0;
        while (written < sz)
        {
            u32 chunk = sz - written;
            if (chunk > 255)
                chunk = 255;
            memcpy(temp, buf + written, chunk);
            temp[chunk] = '\0';
            term__print(temp);
            written += chunk;
        }
        return (int)sz;
    }
    case _dev_com1:
    case _dev_prn:
    case _dev_log:
        for (u32 i = 0; i < sz; i++)
            dev__ser_write_byte((char)buf[i]);
        return (int)sz;
    case _dev_clock:
    {
        int sign = 1;
        int val = 0;
        u32 i = 0;
        while (i < sz && (buf[i] == ' ' || buf[i] == '\t'))
            i++;
        if (i < sz && buf[i] == '+')
        {
            sign = 1;
            i++;
        }
        else if (i < sz && buf[i] == '-')
        {
            sign = -1;
            i++;
        }
        while (i < sz && buf[i] >= '0' && buf[i] <= '9')
        {
            val = val * 10 + (buf[i] - '0');
            i++;
        }
        val *= sign;
        if (val >= -12 && val <= 14)
            sys_tz_offset__ = val;
        return (int)sz;
    }
    case _dev_audio:
    {
        char cmd[128];
        u32 len = (sz < 127) ? sz : 127;
        memcpy(cmd, buf, len);
        cmd[len] = '\0';
        while (len > 0 && (cmd[len - 1] == '\n' || cmd[len - 1] == '\r' || cmd[len - 1] == ' ' || cmd[len - 1] == '\t'))
        {
            cmd[--len] = '\0';
        }
        char *p = cmd;
        while (*p == ' ' || *p == '\t')
            p++;
        if (dev__strcasecmp(p, "stop") == 0)
            sound__stop();
        else if (dev__strcasecmp(p, "beep") == 0)
            sound__beep(1000, 150);
        else if (dev__strcasecmp(p, "mario") == 0)
            sound__play_notes("mario");
        else if (dev__strcasecmp(p, "alert") == 0)
            sound__play_notes("alert");
        else if (dev__strcasecmp(p, "chime") == 0)
            sound__play_notes("chime");
        else if (strncmp(p, "tune:", 5) == 0)
            sound__play_notes(p + 5);
        else if (*p >= '0' && *p <= '9')
        {
            u32 freq = 0;
            while (*p >= '0' && *p <= '9')
            {
                freq = freq * 10 + (u32)(*p - '0');
                p++;
            }
            while (*p == ' ' || *p == '\t')
                p++;
            u32 ms = 200;
            if (*p >= '0' && *p <= '9')
            {
                ms = 0;
                while (*p >= '0' && *p <= '9')
                {
                    ms = ms * 10 + (u32)(*p - '0');
                    p++;
                }
            }
            sound__beep(freq, ms);
        }
        else if (*p != '\0')
        {
            sound__play_notes(p);
        }
        return (int)sz;
    }
    case _dev_loop:
        return loop__write((int)(node->inode_ & 0xFF), off, buf, sz);
    default:
        return -err_inval;
    }
}
static void dev__node_close(struct vfs_node *node)
{
    (void)node;
}
static int dev__node_ioctl(struct vfs_node *node, u64 req, void *arg)
{
    if (!node)
        return -err_inval;
    enum dev_type type = (enum dev_type)(u64)node->ptr_;
    if (type == _dev_con)
    {
        if (req == TIOCGWINSZ)
            return console__fetch_winsize((struct winsize *)arg);
        if (req == TIOCSWINSZ)
            return console__set_winsize((const struct winsize *)arg);
        if (req == TCGETS)
            return console__tcgets((struct termios *)arg);
        if (req == TCSETS || req == TCSETSW || req == TCSETSF)
        {
            if (req == TCSETSF)
                console__flush_input();
            return console__tcsets((const struct termios *)arg);
        }
        if (req == TCFLSH)
        {
            int sel = (int)(u64)arg;
            if (sel == TCIFLUSH || sel == TCIOFLUSH)
                console__flush_input();
            return 0;
        }
        if (req == FIONREAD)
        {
            if (!arg)
                return -err_fault;
            *(int *)arg = has_kbd_char() ? 1 : 0;
            return 0;
        }
        if (req == FIONBIO)
        {
            if (!arg)
                return -err_fault;
            if (*(int *)arg)
                node->flags_ |= O_NONBLOCK;
            else
                node->flags_ &= ~O_NONBLOCK;
            return 0;
        }
        if (req == TIOCSCTTY)
            return 0;
        if (req == TIOCSPGRP)
        {
            if (!arg)
                return -err_fault;
            console__set_fg_pgrp(*(const int *)arg);
            return 0;
        }
        if (req == TIOCGPGRP)
        {
            if (!arg)
                return -err_fault;
            int pg = console__fetch_fg_pgrp();
            if (pg <= 0 && fg_task__ && fg_task__->state_ != _task_dead)
                pg = (fg_task__->pgid_ > 0) ? fg_task__->pgid_ : fg_task__->pid_;
            *(int *)arg = pg;
            return 0;
        }
        return -err_notty;
    }
    return -err_noent;
}
bool dev__is_tty(const struct vfs_node *node)
{
    if (!node || node->read_ != dev__node_read)
        return false;
    return (enum dev_type)(u64)node->ptr_ == _dev_con;
}
struct vfs_node *dev__mk_console_node(int std_fd)
{
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return 0;
    memset(node, 0, sizeof(struct vfs_node));
    strncpy(node->name_, "tty", 255);
    node->flags_ = (std_fd == 0) ? O_RDONLY : O_WRONLY;
    node->mode_ = 0020666U;
    node->refcount_ = 1;
    node->read_ = dev__node_read;
    node->write_ = dev__node_write;
    node->close_ = dev__node_close;
    node->ioctl_ = dev__node_ioctl;
    node->ptr_ = (void *)(u64)_dev_con;
    return node;
}
static bool is_loop_name(const char *name)
{
    return (name[0] == 'l' || name[0] == 'L') && (name[1] == 'o' || name[1] == 'O') && (name[2] == 'o' || name[2] == 'O') && (name[3] == 'p' || name[3] == 'P') && name[4] >= '0' && name[4] <= '7' && name[5] == '\0';
}
static int dev__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    (void)mount;
    return 0;
}
static int dev__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    (void)mount;
    (void)flags;
    if (!path || !out_node)
        return -err_inval;
    const char *name = path;
    while (name[0] == '/')
        name++;
    if (name[0] == '\0')
        return -err_isdir;
    enum dev_type type;
    if (dev__strcasecmp(name, "tty") == 0 && cur_task)
    {
        int pty_id = cur_task->ctty_pty_id_;
        if (pty_id < 0)
        {
            struct vfs_node **cfds = task__fds(cur_task);
            for (int fi = 0; cfds && fi < 3; fi++)
            {
                if (cfds[fi] && cfds[fi]->is_pty_ == 2 && cfds[fi]->ptr_)
                {
                    struct pty_pair *p = (struct pty_pair *)cfds[fi]->ptr_;
                    pty_id = p->id_;
                    break;
                }
            }
        }
        if (pty_id >= 0 && is_pty_active(pty_id))
        {
            struct vfs_node *ptyn = mk_pty_slave_node(pty_id);
            if (!ptyn)
                return -err_nomem;
            *out_node = ptyn;
            return 0;
        }
    }
    if (dev__strcasecmp(name, "NUL") == 0 || dev__strcasecmp(name, "null") == 0)
        type = _dev_nul;
    else if (dev__strcasecmp(name, "ZERO") == 0 || dev__strcasecmp(name, "zero") == 0)
        type = _dev_zero;
    else if (dev__strcasecmp(name, "CON") == 0 || dev__strcasecmp(name, "console") == 0 || dev__strcasecmp(name, "tty") == 0)
        type = _dev_con;
    else if (dev__strcasecmp(name, "COM1") == 0 || dev__strcasecmp(name, "AUX") == 0 || dev__strcasecmp(name, "ttyS0") == 0 || dev__strcasecmp(name, "serial") == 0)
        type = _dev_com1;
    else if (dev__strcasecmp(name, "CSPRNG") == 0 || dev__strcasecmp(name, "RANDOM") == 0 || dev__strcasecmp(name, "URANDOM") == 0)
        type = _dev_csprng;
    else if (dev__strcasecmp(name, "AUDIO") == 0 || dev__strcasecmp(name, "SND") == 0 || dev__strcasecmp(name, "SOUND") == 0 || dev__strcasecmp(name, "SPEAKER") == 0 || dev__strcasecmp(name, "dsp") == 0)
        type = _dev_audio;
    else if (dev__strcasecmp(name, "CLOCK$") == 0 || dev__strcasecmp(name, "CLOCK") == 0 || dev__strcasecmp(name, "RTC") == 0)
        type = _dev_clock;
    else if (dev__strcasecmp(name, "PRN") == 0 || dev__strcasecmp(name, "LPT1") == 0 || dev__strcasecmp(name, "LPT") == 0 || dev__strcasecmp(name, "printer") == 0 || dev__strcasecmp(name, "lp0") == 0)
        type = _dev_prn;
    else if (dev__strcasecmp(name, "LOG") == 0 || dev__strcasecmp(name, "KMSG") == 0)
        type = _dev_log;
    else if (is_loop_name(name))
        type = _dev_loop;
    else
        return -err_noent;
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return -err_nomem;
    memset(node, 0, sizeof(struct vfs_node));
    strncpy(node->name_, name, 255);
    node->size_ = 0;
    if (type == _dev_loop)
    {
        int minor = name[4] - '0';
        node->inode_ = (u32)minor;
        node->mode_ = 0060660U;
        u64 lsz = 0;
        if (loop__fetch_sz(minor, &lsz) == 0)
            node->size_ = (u32)lsz;
    }
    else
        node->mode_ = 0020666U;
    node->read_ = dev__node_read;
    node->write_ = dev__node_write;
    node->close_ = dev__node_close;
    node->ioctl_ = dev__node_ioctl;
    node->ptr_ = (void *)(u64)type;
    *out_node = node;
    return 0;
}
static int dev__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    (void)mount;
    if (!entries || max_entries < 1)
        return -err_inval;
    const char *name = path ? path : "";
    while (name[0] == '/')
        name++;
    if (name[0] != '\0')
        return -err_notdir;
    static const char *const names[] =
        {
            "null", "zero", "console", "ttyS0", "lp0", "clock", "audio", "urandom", "kmsg",
            "loop0", "loop1", "loop2", "loop3", "loop4", "loop5", "loop6", "loop7"};
    int count = (int)(sizeof(names) / sizeof(names[0]));
    if (count > max_entries)
        count = max_entries;
    for (int i = 0; i < count; i++)
    {
        strncpy(entries[i].name_, names[i], 63);
        entries[i].name_[63] = '\0';
        entries[i].size_ = 0;
        entries[i].is_dir_ = false;
    }
    return count;
}
static int dev__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!path || !out_st)
        return -err_inval;
    const char *name = path;
    if (name[0] == '/')
        name++;
    if (name[0] == '\0')
    {
        out_st->is_dir_ = 1;
        out_st->mode_ = 0040555U;
        out_st->size_ = 0;
        return 0;
    }
    if (dev__strcasecmp(name, "NUL") == 0 || dev__strcasecmp(name, "null") == 0 ||
        dev__strcasecmp(name, "ZERO") == 0 || dev__strcasecmp(name, "zero") == 0 ||
        dev__strcasecmp(name, "CON") == 0 || dev__strcasecmp(name, "console") == 0 ||
        dev__strcasecmp(name, "tty") == 0 ||
        dev__strcasecmp(name, "COM1") == 0 || dev__strcasecmp(name, "AUX") == 0 ||
        dev__strcasecmp(name, "ttyS0") == 0 ||
        dev__strcasecmp(name, "CSPRNG") == 0 || dev__strcasecmp(name, "RANDOM") == 0 ||
        dev__strcasecmp(name, "URANDOM") == 0 ||
        dev__strcasecmp(name, "AUDIO") == 0 || dev__strcasecmp(name, "SND") == 0 ||
        dev__strcasecmp(name, "SOUND") == 0 || dev__strcasecmp(name, "SPEAKER") == 0 ||
        dev__strcasecmp(name, "dsp") == 0 ||
        dev__strcasecmp(name, "CLOCK$") == 0 || dev__strcasecmp(name, "CLOCK") == 0 ||
        dev__strcasecmp(name, "RTC") == 0 ||
        dev__strcasecmp(name, "PRN") == 0 || dev__strcasecmp(name, "LPT1") == 0 ||
        dev__strcasecmp(name, "printer") == 0 ||
        dev__strcasecmp(name, "LOG") == 0 || dev__strcasecmp(name, "KMSG") == 0)
    {
        out_st->is_dir_ = 0;
        out_st->mode_ = 0020666U;
        out_st->size_ = 0;
        return 0;
    }
    if (is_loop_name(name))
    {
        out_st->is_dir_ = 0;
        out_st->mode_ = 0060660U;
        out_st->size_ = 0;
        u64 lsz = 0;
        if (loop__fetch_sz(name[4] - '0', &lsz) == 0)
            out_st->size_ = (u32)lsz;
        return 0;
    }
    return -err_noent;
}
struct vfs_fs_ops dev_fs_ops__ =
    {
        .name_ = "devfs",
        .mount_ = dev__mount,
        .open_node_ = dev__open_node,
        .readdir_ = dev__readdir,
        .mkdir_ = 0,
        .unlink_ = 0,
        .rename_ = 0,
        .stat_ = dev__stat};

// end