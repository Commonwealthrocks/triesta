// devfs.c
// last updated: 25/12/2026
#include "devfs_internal.h"
#include "posix/errno.h"
#include "posix/fcntl.h"
#include "posix/termios.h"
#include "core/io.h"
#include "core/serial.h"
#include "core/task.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "drivers/blkdev.h"
#include "drivers/keyboard.h"
#include "drivers/pty.h"
#include "drivers/sound.h"
#include "drivers/terminal.h"
#include "drivers/video.h"
#include "fs/ext2.h"
#include "fs/ext4.h"
#include "fs/fat32.h"
#include "mm/heap.h"
enum dev_type
{
    _dev_nul = 0,
    _dev_zero,
    _dev_con,
    _dev_tty1,
    _dev_tty2,
    _dev_tty3,
    _dev_tty4,
    _dev_com1,
    _dev_csprng,
    _dev_audio,
    _dev_clock,
    _dev_rtc,
    _dev_prn,
    _dev_log,
    _dev_storage,
    _dev_screen
};
struct dev_dyn_buf
{
    char *data_;
    u32 len_;
    u32 cap_;
};
extern void rtc__fetch_info(u32 out_info[8]);
extern int sys_tz_offset__;
int devfs__strcasecmp(const char *a, const char *b)
{
    while (*a && *b)
    {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb + 32);
        if (ca != cb)
            return (int)(u8)ca - (int)(u8)cb;
        a++;
        b++;
    }
    return (int)(u8)*a - (int)(u8)*b;
}
static inline void ser_wait_empty(void)
{
    if (!has_serial_uart__)
        return;
    int timeout = 200000;
    while (--timeout > 0)
    {
        u8 lsr = inb(0x3F8 + 5);
        if (lsr == 0xFFU || (lsr & 0x20U) != 0)
            break;
        __asm__ __volatile__("pause");
    }
}
static inline void ser_write_byte(char c)
{
    if (!has_serial_uart__)
        return;
    ser_wait_empty();
    outb(0x3F8, (u8)c);
}
static void db_append(struct dev_dyn_buf *db, const char *s)
{
    if (!db || !s)
        return;
    u32 slen = (u32)strlen(s);
    if (db->len_ + slen + 1 > db->cap_)
    {
        u32 ncap = db->cap_ ? db->cap_ * 2 : 512U;
        while (ncap < db->len_ + slen + 1)
            ncap *= 2;
        char *nb = (char *)malloc_kern(ncap);
        if (!nb)
            return;
        if (db->data_)
        {
            memcpy(nb, db->data_, db->len_);
            mfree_kern(db->data_);
        }
        db->data_ = nb;
        db->cap_ = ncap;
    }
    memcpy(db->data_ + db->len_, s, slen);
    db->len_ += slen;
    db->data_[db->len_] = '\0';
}
static void db_append_u64(struct dev_dyn_buf *db, u64 v, int base, int pad, bool up)
{
    char tmp[32];
    int i = 0;
    const char *digits = up ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0)
    {
        tmp[i++] = '0';
    }
    else
    {
        while (v > 0 && i < 31)
        {
            tmp[i++] = digits[v % (u64)base];
            v /= (u64)base;
        }
    }
    while (i < pad && i < 31)
        tmp[i++] = '0';
    char out[33];
    int j = 0;
    while (i > 0)
        out[j++] = tmp[--i];
    out[j] = '\0';
    db_append(db, out);
}
static void db_append_kv_u64(struct dev_dyn_buf *db, const char *key, u64 val)
{
    db_append(db, key);
    db_append_u64(db, val, 10, 0, false);
    db_append(db, "\n");
}
static void db_append_dt(struct dev_dyn_buf *db, u32 y, u32 mo, u32 d, u32 h, u32 mi, u32 s)
{
    db_append_u64(db, y, 10, 4, false);
    db_append(db, "-");
    db_append_u64(db, mo, 10, 2, false);
    db_append(db, "-");
    db_append_u64(db, d, 10, 2, false);
    db_append(db, " ");
    db_append_u64(db, h, 10, 2, false);
    db_append(db, ":");
    db_append_u64(db, mi, 10, 2, false);
    db_append(db, ":");
    db_append_u64(db, s, 10, 2, false);
}
static char *gen_rtc_text(u32 *out_len)
{
    u32 info[8] = {0};
    rtc__fetch_info(info);
    struct dev_dyn_buf db = {0, 0, 0};
    db_append(&db, "driver: mc146818 cmos rtc (0x70/0x71)\n");
    db_append(&db, "utc:    ");
    db_append_dt(&db, info[0], info[1], info[2], info[6], info[4], info[5]);
    db_append(&db, "\ntz:     utc");
    db_append(&db, (sys_tz_offset__ >= 0) ? "+" : "-");
    int abs_off = (sys_tz_offset__ >= 0) ? sys_tz_offset__ : -sys_tz_offset__;
    db_append_u64(&db, (u64)abs_off, 10, 2, false);
    db_append(&db, ":00\nlocal:  ");
    db_append_dt(&db, info[0], info[1], info[2], info[3], info[4], info[5]);
    db_append(&db, "\n");
    *out_len = db.len_;
    return db.data_;
}
static char *gen_screen_text(u32 *out_len)
{
    struct dev_dyn_buf db = {0, 0, 0};
    db_append(&db, "driver: vbe / bochs bga framebuffer\n");
    u64 phys = 0;
    u32 w = 0;
    u32 h = 0;
    u32 pitch = 0;
    u32 bpp = 0;
    video__fetch_fb_info(&phys, 0, &w, &h, &pitch, &bpp);
    if (!phys || w == 0 || h == 0)
    {
        db_append(&db, "status: headless\n");
        *out_len = db.len_;
        return db.data_;
    }
    db_append(&db, "res:    ");
    db_append_u64(&db, w, 10, 0, false);
    db_append(&db, "x");
    db_append_u64(&db, h, 10, 0, false);
    db_append(&db, " @ ");
    db_append_u64(&db, bpp, 10, 0, false);
    db_append(&db, "bpp\npitch:  ");
    db_append_u64(&db, pitch, 10, 0, false);
    db_append(&db, " bytes\nfb:     0x");
    bool is_unpriv = (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0);
    db_append_u64(&db, is_unpriv ? 0ULL : phys, 16, 8, false);
    db_append(&db, "\n");
    *out_len = db.len_;
    return db.data_;
}
static char *gen_storage_text(u32 *out_len)
{
    struct dev_dyn_buf db = {0, 0, 0};
    db_append(&db, "driver: ata/ahci/nvme + block lru cache\n");
    for (int d = 0; d < BLKDEV_MAX; d++)
    {
        const struct blk_dev *bd = blk__fetch_dev(d);
        if (!bd)
            continue;
        db_append(&db, "[blkdev #");
        db_append_u64(&db, (u64)d, 10, 0, false);
        db_append(&db, "] ");
        db_append(&db, bd->name_);
        if (bd->ctrl_[0])
        {
            db_append(&db, " (");
            db_append(&db, bd->ctrl_);
            db_append(&db, ")");
        }
        db_append(&db, " ");
        db_append_u64(&db, (bd->total_sects_ * (u64)bd->sect_sz_) / (1024ULL * 1024ULL), 10, 0, false);
        db_append(&db, " MiB\n");
    }
    struct vfs_mount *mounts[64];
    int mcnt = vfs__fetch_mounts_ref(mounts, 64);
    for (int i = 0; i < mcnt; i++)
    {
        struct vfs_mount *m = mounts[i];
        if (!m || !m->ops_ || !m->ops_->name_)
            continue;
        bool is_ext2 = (strcmp(m->ops_->name_, "ext2") == 0 && m->fs_data_);
        bool is_ext4 = (strcmp(m->ops_->name_, "ext4") == 0 && m->fs_data_);
        bool is_fat32 = (strcmp(m->ops_->name_, "fat32") == 0 && m->fs_data_);
        if (!is_ext2 && !is_ext4 && !is_fat32)
            continue;
        const struct blk_dev *bd = blk__fetch_dev(m->drive_);
        db_append(&db, "\n[drive: ");
        if (m->drive_label_[0])
        {
            char low[16];
            int k = 0;
            while (m->drive_label_[k] && k < 15)
            {
                char ch = m->drive_label_[k];
                if (ch >= 'A' && ch <= 'Z')
                    ch = (char)(ch + 32);
                low[k++] = ch;
            }
            low[k] = '\0';
            db_append(&db, low);
        }
        else
        {
            db_append(&db, bd ? bd->name_ : "blk");
        }
        db_append(&db, "]\nmount:        ");
        db_append(&db, m->mount_point_);
        db_append(&db, "\ndev:          ");
        db_append(&db, bd ? bd->name_ : "blk");
        db_append(&db, "\nfs:           ");
        db_append(&db, m->ops_->name_);
        db_append(&db, "\n");
        if (is_ext2)
        {
            struct ext2_fs_info *fs = (struct ext2_fs_info *)m->fs_data_;
            kmutex__lock(&fs->lock_);
            u32 blk_sz = fs->blk_sz_;
            u32 tot_blks = fs->sb_.s_blocks_count_;
            u32 free_blks = fs->sb_.s_free_blocks_count_;
            u32 tot_inos = fs->sb_.s_inodes_count_;
            u32 free_inos = fs->sb_.s_free_inodes_count_;
            char label[17];
            memcpy(label, fs->sb_.s_volume_name_, 16);
            label[16] = '\0';
            kmutex__unlock(&fs->lock_);
            u64 total_bytes = (u64)tot_blks * blk_sz;
            u32 used_blks = (tot_blks >= free_blks) ? (tot_blks - free_blks) : 0;
            u32 used_inodes = (tot_inos >= free_inos) ? (tot_inos - free_inos) : 0;
            db_append_kv_u64(&db, "blk_sz:       ", blk_sz);
            db_append_kv_u64(&db, "total_blks:   ", tot_blks);
            db_append_kv_u64(&db, "free_blks:    ", free_blks);
            db_append_kv_u64(&db, "used_blks:    ", used_blks);
            db_append_kv_u64(&db, "total_inodes: ", tot_inos);
            db_append_kv_u64(&db, "free_inodes:  ", free_inos);
            db_append_kv_u64(&db, "used_inodes:  ", used_inodes);
            db_append_kv_u64(&db, "total_mb:     ", total_bytes / (1024ULL * 1024ULL));
            db_append(&db, "label:        ");
            db_append(&db, label[0] ? label : "(none)");
            db_append(&db, "\n");
        }
        else if (is_ext4)
        {
            struct ext4_fs_info *fs = (struct ext4_fs_info *)m->fs_data_;
            kmutex__lock(&fs->lock_);
            u32 blk_sz = fs->blk_sz_;
            u64 tot_blks = fs->blocks_count_;
            u64 free_blks = fs->free_blocks_count_;
            u32 tot_inos = fs->sb_.s_inodes_count_;
            u32 free_inos = fs->sb_.s_free_inodes_count_;
            char label[17];
            memcpy(label, fs->sb_.s_volume_name_, 16);
            label[16] = '\0';
            kmutex__unlock(&fs->lock_);
            u64 total_bytes = tot_blks * (u64)blk_sz;
            u64 used_blks = (tot_blks >= free_blks) ? (tot_blks - free_blks) : 0ULL;
            u32 used_inodes = (tot_inos >= free_inos) ? (tot_inos - free_inos) : 0U;
            db_append_kv_u64(&db, "blk_sz:       ", blk_sz);
            db_append_kv_u64(&db, "total_blks:   ", tot_blks);
            db_append_kv_u64(&db, "free_blks:    ", free_blks);
            db_append_kv_u64(&db, "used_blks:    ", used_blks);
            db_append_kv_u64(&db, "total_inodes: ", tot_inos);
            db_append_kv_u64(&db, "free_inodes:  ", free_inos);
            db_append_kv_u64(&db, "used_inodes:  ", used_inodes);
            db_append_kv_u64(&db, "total_mb:     ", total_bytes / (1024ULL * 1024ULL));
            db_append(&db, "label:        ");
            db_append(&db, label[0] ? label : "(none)");
            db_append(&db, "\n");
        }
        else
        {
            struct fat32_fs_info *fs = (struct fat32_fs_info *)m->fs_data_;
            kmutex__lock(&fs->lock_);
            u16 bps = fs->bpb_.bytes_per_sector_;
            u8 spc = fs->bpb_.sectors_per_cluster_;
            u32 tot_cl = fs->total_clusters_;
            u32 free_cl = fs->free_clusters_;
            u32 vol_id = fs->bpb_.volume_id_;
            char label[12];
            memcpy(label, fs->bpb_.volume_label_, 11);
            label[11] = '\0';
            kmutex__unlock(&fs->lock_);
            u32 clust_bytes = (u32)bps * spc;
            u32 used_clust = (tot_cl >= free_cl) ? (tot_cl - free_cl) : 0;
            u64 total_bytes = (u64)tot_cl * clust_bytes;
            db_append_kv_u64(&db, "sector_sz:    ", bps);
            db_append_kv_u64(&db, "clust_sz:     ", clust_bytes);
            db_append_kv_u64(&db, "total_clust:  ", tot_cl);
            db_append_kv_u64(&db, "free_clust:   ", free_cl);
            db_append_kv_u64(&db, "used_clust:   ", used_clust);
            db_append_kv_u64(&db, "total_mb:     ", total_bytes / (1024ULL * 1024ULL));
            db_append(&db, "vol_id:       ");
            db_append_u64(&db, (vol_id >> 16) & 0xFFFFU, 16, 4, true);
            db_append(&db, "-");
            db_append_u64(&db, vol_id & 0xFFFFU, 16, 4, true);
            for (int k = 10; k >= 0 && label[k] == ' '; k--)
                label[k] = '\0';
            db_append(&db, "\nlabel:        ");
            db_append(&db, label[0] ? label : "(none)");
            db_append(&db, "\n");
        }
    }
    for (int i = 0; i < mcnt; i++)
        vfs__mount_dec_ref(mounts[i]);
    *out_len = db.len_;
    return db.data_;
}
static int read_static_buf(const char *src, u32 slen, u64 off, u32 sz, u8 *buf)
{
    if (!src || off >= slen)
        return 0;
    u32 rem = slen - (u32)off;
    u32 take = (sz < rem) ? sz : rem;
    memcpy(buf, src + off, take);
    return (int)take;
}
static int dev__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    mount->fs_data_ = (void *)1;
    return 0;
}
static int dev__node_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    if (!node || !buf || sz == 0)
        return 0;
    enum dev_type type = (enum dev_type)(u64)node->ptr_;
    switch (type)
    {
    case _dev_nul:
        return 0;
    case _dev_zero:
        memset(buf, 0, sz);
        return (int)sz;
    case _dev_csprng:
        csprng__fetch_bytes(buf, sz);
        return (int)sz;
    case _dev_con:
    case _dev_tty1:
    case _dev_tty2:
    case _dev_tty3:
    case _dev_tty4:
        return console__tty_read(buf, sz, (node->flags_ & O_NONBLOCK) != 0);
    case _dev_com1:
    {
        if (!has_serial_uart__)
            return -err_nodev;
        if (node->flags_ & O_NONBLOCK)
        {
            if (!has_serial_rx())
                return -err_again;
        }
        while (!has_serial_rx())
        {
            if (cur_task && task__pending_unblocked(cur_task) != 0)
                return -err_intr;
            __asm__ __volatile__("hlt");
        }
        buf[0] = (u8)serial__read_byte();
        return 1;
    }
    case _dev_clock:
    {
        u32 info[8] = {0};
        rtc__fetch_info(info);
        char line[32];
        int p = 0;
        line[p++] = (char)('0' + (info[0] / 1000) % 10);
        line[p++] = (char)('0' + (info[0] / 100) % 10);
        line[p++] = (char)('0' + (info[0] / 10) % 10);
        line[p++] = (char)('0' + (info[0] % 10));
        line[p++] = '-';
        line[p++] = (char)('0' + (info[1] / 10) % 10);
        line[p++] = (char)('0' + (info[1] % 10));
        line[p++] = '-';
        line[p++] = (char)('0' + (info[2] / 10) % 10);
        line[p++] = (char)('0' + (info[2] % 10));
        line[p++] = ' ';
        line[p++] = (char)('0' + (info[3] / 10) % 10);
        line[p++] = (char)('0' + (info[3] % 10));
        line[p++] = ':';
        line[p++] = (char)('0' + (info[4] / 10) % 10);
        line[p++] = (char)('0' + (info[4] % 10));
        line[p++] = ':';
        line[p++] = (char)('0' + (info[5] / 10) % 10);
        line[p++] = (char)('0' + (info[5] % 10));
        line[p++] = '\n';
        line[p] = '\0';
        return read_static_buf(line, (u32)p, off, sz, buf);
    }
    case _dev_audio:
    {
        static const char msg[] =
            "driver: pc speaker (8254 pit ch2)\n"
            "ports:  0x42, 0x43, 0x61\n"
            "cmds:   stop | beep | mario | alert | chime | tune:<notes> | <hz> [ms]\n";
        return read_static_buf(msg, (u32)(sizeof(msg) - 1), off, sz, buf);
    }
    case _dev_rtc:
    {
        u32 len = 0;
        char *txt = gen_rtc_text(&len);
        int rc = read_static_buf(txt, len, off, sz, buf);
        if (txt)
            mfree_kern(txt);
        return rc;
    }
    case _dev_screen:
    {
        u32 len = 0;
        char *txt = gen_screen_text(&len);
        int rc = read_static_buf(txt, len, off, sz, buf);
        if (txt)
            mfree_kern(txt);
        return rc;
    }
    case _dev_storage:
    {
        u32 len = 0;
        char *txt = gen_storage_text(&len);
        int rc = read_static_buf(txt, len, off, sz, buf);
        if (txt)
            mfree_kern(txt);
        return rc;
    }
    default:
        return 0;
    }
}
static int parse_tz_write(const u8 *buf, u32 sz)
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
        return (int)sz;
    case _dev_csprng:
    {
        u32 mix_len = (sz > 4096U) ? 4096U : sz;
        csprng__add_entropy(buf, mix_len);
        return (int)sz;
    }
    case _dev_con:
    case _dev_tty1:
    case _dev_tty2:
    case _dev_tty3:
    case _dev_tty4:
    {
        int target_vt = (type == _dev_con) ? -1 : (int)(type - _dev_tty1);
        char temp[256];
        u32 written = 0;
        while (written < sz)
        {
            u32 chunk = sz - written;
            if (chunk > 255)
            {
                chunk = 255;
                for (u32 b = chunk - 1; b > chunk - 16; b--)
                {
                    if (buf[written + b] == 0x1B)
                    {
                        chunk = b;
                        break;
                    }
                }
            }
            u32 out = 0;
            for (u32 i = 0; i < chunk; i++)
            {
                if (buf[written + i] != 0)
                    temp[out++] = (char)buf[written + i];
            }
            temp[out] = '\0';
            if (out > 0)
            {
                if (target_vt >= 0)
                    term__print_vt(target_vt, temp);
                else
                    term__print(temp);
            }
            written += chunk;
        }
        return (int)sz;
    }
    case _dev_com1:
        if (!has_serial_uart__)
            return -err_nodev;
        for (u32 i = 0; i < sz; i++)
            ser_write_byte((char)buf[i]);
        return (int)sz;
    case _dev_prn:
    case _dev_log:
        for (u32 i = 0; i < sz; i++)
            ser_write_byte((char)buf[i]);
        return (int)sz;
    case _dev_clock:
    case _dev_rtc:
        return parse_tz_write(buf, sz);
    case _dev_audio:
    {
        char cmd[128];
        u32 len = (sz < 127) ? sz : 127;
        memcpy(cmd, buf, len);
        cmd[len] = '\0';
        while (len > 0 && (cmd[len - 1] == '\n' || cmd[len - 1] == '\r' || cmd[len - 1] == ' ' || cmd[len - 1] == '\t'))
            cmd[--len] = '\0';
        char *p = cmd;
        while (*p == ' ' || *p == '\t')
            p++;
        if (devfs__strcasecmp(p, "stop") == 0)
            sound__stop();
        else if (devfs__strcasecmp(p, "beep") == 0)
            sound__beep(1000, 150);
        else if (devfs__strcasecmp(p, "mario") == 0)
            sound__play_notes("mario");
        else if (devfs__strcasecmp(p, "alert") == 0)
            sound__play_notes("alert");
        else if (devfs__strcasecmp(p, "chime") == 0)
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
    bool is_con_tty = (type == _dev_con || (type >= _dev_tty1 && type <= _dev_tty4));
    if (!is_con_tty)
        return -err_notty;
    if (req == TIOCGCONSOLE)
    {
        if (!arg)
            return -err_fault;
        term__format_info((char *)arg, 512);
        return 0;
    }
    if (req == TIOCSCONSOLE)
    {
        if (!arg)
            return -err_fault;
        struct console_ctl_req req_copy;
        memcpy(&req_copy, arg, sizeof(req_copy));
        req_copy.key_[sizeof(req_copy.key_) - 1] = '\0';
        req_copy.val_[sizeof(req_copy.val_) - 1] = '\0';
        if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        {
            bool is_allowed_reload = (devfs__strcasecmp(req_copy.key_, "reload") == 0 && (req_copy.val_[0] == '\0' || strcmp(req_copy.val_, "/System/Configuration/console.ini") == 0));
            if (!is_allowed_reload && req_copy.val_[0] == '/' && strncmp(req_copy.val_, "/System/Fonts/", 14) != 0)
                return -err_perm;
            if (strstr(req_copy.val_, "..") != 0)
                return -err_perm;
        }
        return (term__apply_setting(req_copy.key_, req_copy.val_) == 0) ? 0 : -err_inval;
    }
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
    if (req == TCXONC)
    {
        int act = (int)(u64)arg;
        if (act == 0)
            console__set_output_paused(true);
        else if (act == 1)
            console__set_output_paused(false);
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
        int pg = *(const int *)arg;
        if (pg <= 1)
            return -err_inval;
        int bg_rc = console__check_bg_tcset();
        if (bg_rc < 0)
            return bg_rc;
        if (!is_task_pgrp_settable(cur_task, pg))
            return -err_perm;
        console__set_fg_pgrp(pg);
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
bool dev__is_tty(const struct vfs_node *node)
{
    if (!node || node->read_ != dev__node_read)
        return false;
    enum dev_type t = (enum dev_type)(u64)node->ptr_;
    return t == _dev_con || (t >= _dev_tty1 && t <= _dev_tty4);
}
struct vfs_node *dev__mk_console_node(int std_fd)
{
    (void)std_fd;
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return 0;
    memset(node, 0, sizeof(struct vfs_node));
    strncpy(node->name_, "tty", 255);
    node->flags_ = O_RDWR;
    node->mode_ = 0020666U;
    node->refcount_ = 1;
    node->read_ = dev__node_read;
    node->write_ = dev__node_write;
    node->close_ = dev__node_close;
    node->ioctl_ = dev__node_ioctl;
    node->ptr_ = (void *)(u64)_dev_con;
    return node;
}
static bool match_char_dev(const char *name, enum dev_type *out_type)
{
    static const struct
    {
        const char *alias_;
        enum dev_type type_;
    } map[] = {
        {"nul", _dev_nul}, {"null", _dev_nul}, {"zero", _dev_zero}, {"con", _dev_con}, {"console", _dev_con}, {"tty1", _dev_tty1}, {"tty2", _dev_tty2}, {"tty3", _dev_tty3}, {"tty4", _dev_tty4}, {"com1", _dev_com1}, {"aux", _dev_com1}, {"ttys0", _dev_com1}, {"csprng", _dev_csprng}, {"random", _dev_csprng}, {"urandom", _dev_csprng}, {"audio", _dev_audio}, {"snd", _dev_audio}, {"sound", _dev_audio}, {"speaker", _dev_audio}, {"dsp", _dev_audio}, {"clock$", _dev_clock}, {"clock", _dev_clock}, {"rtc", _dev_rtc}, {"prn", _dev_prn}, {"lpt1", _dev_prn}, {"printer", _dev_prn}, {"lp0", _dev_prn}, {"log", _dev_log}, {"kmsg", _dev_log}, {"storage", _dev_storage}, {"screen", _dev_screen}};
    for (u32 i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        if (devfs__strcasecmp(name, map[i].alias_) == 0)
        {
            *out_type = map[i].type_;
            return true;
        }
    }
    return false;
}
static u32 dev__mode_for_type(const char *name, enum dev_type type)
{
    if (type == _dev_nul || type == _dev_zero || type == _dev_csprng || type == _dev_audio)
        return 0020666U;
    if (type == _dev_con && name && devfs__strcasecmp(name, "tty") == 0)
        return 0020666U;
    if (type == _dev_clock || type == _dev_rtc)
        return 0020644U;
    if (type == _dev_storage || type == _dev_screen)
        return 0020444U;
    return 0020600U;
}
static int dev__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    (void)mount;
    if (!path || !out_node)
        return -err_inval;
    const char *name = path;
    while (name[0] == '/')
        name++;
    if (name[0] == '\0' || devfs__strcasecmp(name, "pts") == 0)
    {
        if (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND))
            return -err_isdir;
        struct vfs_node *dnode = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
        if (!dnode)
            return -err_nomem;
        memset(dnode, 0, sizeof(*dnode));
        strncpy(dnode->name_, name[0] ? name : "/", sizeof(dnode->name_) - 1);
        dnode->mode_ = 0040555U;
        dnode->refcount_ = 1;
        *out_node = dnode;
        return 0;
    }
    if (devfs__strcasecmp(name, "ptmx") == 0)
        return pty__alloc_ptmx(out_node);
    if (devfs__strcasecmp(name, "fb0") == 0)
        return devfs__fb_open(flags, out_node);
    if (devfs__strcasecmp(name, "tty") == 0)
    {
        if (cur_task && cur_task->ctty_pty_id_ >= 0 && is_pty_active(cur_task->ctty_pty_id_))
        {
            struct vfs_node *snode = mk_pty_slave_node(cur_task->ctty_pty_id_);
            if (!snode)
                return -err_nxio;
            *out_node = snode;
            return 0;
        }
    }
    enum dev_type type = _dev_nul;
    bool is_tty_alias = (devfs__strcasecmp(name, "tty") == 0);
    if (is_tty_alias)
        type = _dev_con;
    else if (!match_char_dev(name, &type))
        return devfs__blk_open(name, flags, out_node);
    u32 dev_mode = dev__mode_for_type(name, type);
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        bool is_wr = (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND)) != 0;
        if ((dev_mode & 0004U) == 0)
            return -err_acces;
        if (is_wr && (dev_mode & 0002U) == 0)
            return -err_acces;
    }
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return -err_nomem;
    memset(node, 0, sizeof(struct vfs_node));
    strncpy(node->name_, name, sizeof(node->name_) - 1);
    node->mode_ = dev_mode;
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
    static const char *const names[] = {
        ".", "..", "null", "zero", "console", "tty", "tty1", "tty2", "tty3", "tty4",
        "ptmx", "pts", "fb0", "ttyS0", "lp0", "clock", "rtc", "audio", "sound",
        "storage", "screen", "urandom", "random", "kmsg"};
    int count = 0;
    for (u32 i = 0; i < sizeof(names) / sizeof(names[0]) && count < max_entries; i++)
    {
        strncpy(entries[count].name_, names[i], sizeof(entries[count].name_) - 1);
        entries[count].name_[sizeof(entries[count].name_) - 1] = '\0';
        entries[count].size_ = 0;
        entries[count].is_dir_ = (strcmp(names[i], ".") == 0 || strcmp(names[i], "..") == 0 || strcmp(names[i], "pts") == 0);
        count++;
    }
    devfs__blk_readdir(entries, max_entries, &count);
    return count;
}
static int dev__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!path || !out_st)
        return -err_inval;
    const char *name = path;
    while (name[0] == '/')
        name++;
    if (name[0] == '\0' || devfs__strcasecmp(name, "pts") == 0)
    {
        out_st->is_dir_ = 1;
        out_st->mode_ = 0040555U;
        out_st->size_ = 0;
        return 0;
    }
    if (devfs__strcasecmp(name, "ptmx") == 0 || devfs__strcasecmp(name, "tty") == 0)
    {
        out_st->is_dir_ = 0;
        out_st->mode_ = 0020666U;
        out_st->size_ = 0;
        return 0;
    }
    if (devfs__strcasecmp(name, "fb0") == 0)
        return devfs__fb_stat(out_st);
    enum dev_type type = _dev_nul;
    if (match_char_dev(name, &type))
    {
        out_st->is_dir_ = 0;
        out_st->mode_ = dev__mode_for_type(name, type);
        out_st->size_ = 0;
        return 0;
    }
    return devfs__blk_stat(name, out_st);
}
struct vfs_fs_ops dev_fs_ops__ = {
    .name_ = "devfs",
    .mount_ = dev__mount,
    .open_node_ = dev__open_node,
    .readdir_ = dev__readdir,
    .mkdir_ = 0,
    .unlink_ = 0,
    .rename_ = 0,
    .stat_ = dev__stat};

// end