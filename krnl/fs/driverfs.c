// driverfs.c
// last updated: 26/11/2026
#include "driverfs.h"
#include "posix/errno.h"
#include "posix/termios.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "drivers/blkdev.h"
#include "drivers/keyboard.h"
#include "drivers/netdev.h"
#include "drivers/pci.h"
#include "drivers/sound.h"
#include "drivers/terminal.h"
#include "drivers/video.h"
#include "drivers/xhci.h"
#include "ext2.h"
#include "fat32.h"
#include "mm/heap.h"
#include "net/net.h"
#include "vfs.h"
extern int sys_tz_offset__;
extern void rtc__fetch_info(u32 out_info[8]);
enum drv_kind
{
    _drv_text = 0,
    _drv_rtc,
    _drv_sound,
    _drv_zero,
    _drv_null,
    _drv_random
};
struct drv_file_data
{
    char *buf_;
    u32 len_;
    enum drv_kind kind_;
};
struct drv_buf
{
    char *data_;
    u32 len_;
    u32 cap_;
};
static const char *const drv_nodes__[] =
{
    "rtc", "screen", "storage", "sound", "net", "keyboard", "terminal", "pci", "usb", "zero", "null", "random"
};
#define DRV_NODE_CNT 12
static int drv__buf_ensure(struct drv_buf *db, u32 extra)
{
    u32 needed = db->len_ + extra + 1;
    if (needed <= db->cap_)
        return 0;
    u32 cap = db->cap_ ? db->cap_ : 512U;
    while (cap < needed)
        cap *= 2U;
    char *nb = (char *)malloc_kern(cap);
    if (!nb)
        return -err_nomem;
    if (db->data_ && db->len_ > 0)
        memcpy(nb, db->data_, db->len_);
    nb[db->len_] = '\0';
    if (db->data_)
        mfree_kern(db->data_);
    db->data_ = nb;
    db->cap_ = cap;
    return 0;
}
static void drv__append(struct drv_buf *db, const char *s)
{
    if (!s)
        return;
    u32 len = (u32)strlen(s);
    if (drv__buf_ensure(db, len) != 0)
        return;
    memcpy(db->data_ + db->len_, s, len);
    db->len_ += len;
    db->data_[db->len_] = '\0';
}
static void drv__append_u64(struct drv_buf *db, u64 num, int base, int pad, bool is_upper)
{
    char tmp[32];
    int i = 0;
    if (num == 0)
        tmp[i++] = '0';
    else
    {
        while (num != 0)
        {
            u64 rem = num % (u64)base;
            char base_ch = is_upper ? 'A' : 'a';
            tmp[i++] = (char)((rem > 9) ? (rem - 10) + base_ch : rem + '0');
            num /= (u64)base;
        }
    }
    while (i < pad && i < 31)
        tmp[i++] = '0';
    char out[32];
    int j = 0;
    while (i > 0)
        out[j++] = tmp[--i];
    out[j] = '\0';
    drv__append(db, out);
}
static void drv__append_kv_u64(struct drv_buf *db, const char *key, u64 val)
{
    drv__append(db, key);
    drv__append_u64(db, val, 10, 0, false);
    drv__append(db, "\n");
}
static void drv__append_ip(struct drv_buf *db, u32 ip)
{
    drv__append_u64(db, ip & 0xFFU, 10, 0, false);
    drv__append(db, ".");
    drv__append_u64(db, (ip >> 8) & 0xFFU, 10, 0, false);
    drv__append(db, ".");
    drv__append_u64(db, (ip >> 16) & 0xFFU, 10, 0, false);
    drv__append(db, ".");
    drv__append_u64(db, (ip >> 24) & 0xFFU, 10, 0, false);
}
static void drv__append_date_time(struct drv_buf *db, u32 y, u32 mo, u32 d, u32 h, u32 mi, u32 s)
{
    drv__append_u64(db, y, 10, 4, false);
    drv__append(db, "-");
    drv__append_u64(db, mo, 10, 2, false);
    drv__append(db, "-");
    drv__append_u64(db, d, 10, 2, false);
    drv__append(db, " ");
    drv__append_u64(db, h, 10, 2, false);
    drv__append(db, ":");
    drv__append_u64(db, mi, 10, 2, false);
    drv__append(db, ":");
    drv__append_u64(db, s, 10, 2, false);
}
static char *drv__gen_rtc(u32 *out_len)
{
    u32 info[8] = {0};
    rtc__fetch_info(info);
    struct drv_buf db = {0, 0, 0};
    drv__append(&db, "driver: mc146818 cmos rtc (0x70/0x71)\n");
    drv__append(&db, "utc:    ");
    drv__append_date_time(&db, info[0], info[1], info[2], info[6], info[4], info[5]);
    drv__append(&db, "\ntz:     utc");
    drv__append(&db, (sys_tz_offset__ >= 0) ? "+" : "-");
    int abs_off = (sys_tz_offset__ >= 0) ? sys_tz_offset__ : -sys_tz_offset__;
    drv__append_u64(&db, (u64)abs_off, 10, 2, false);
    drv__append(&db, ":00\nlocal:  ");
    drv__append_date_time(&db, info[0], info[1], info[2], info[3], info[4], info[5]);
    drv__append(&db, "\n");
    *out_len = db.len_;
    return db.data_;
}
static char *drv__gen_screen(u32 *out_len)
{
    struct drv_buf db = {0, 0, 0};
    drv__append(&db, "driver: vbe / bochs bga framebuffer\n");
    if (FB_ADDR == 0 || FB_WIDTH == 0 || FB_HEIGHT == 0)
    {
        drv__append(&db, "status: headless\n");
        *out_len = db.len_;
        return db.data_;
    }
    drv__append(&db, "res:    ");
    drv__append_u64(&db, FB_WIDTH, 10, 0, false);
    drv__append(&db, "x");
    drv__append_u64(&db, FB_HEIGHT, 10, 0, false);
    drv__append(&db, " @ ");
    drv__append_u64(&db, FB_BPP, 10, 0, false);
    drv__append(&db, "bpp\npitch:  ");
    drv__append_u64(&db, FB_PITCH, 10, 0, false);
    drv__append(&db, " bytes\nfb:     0x");
    drv__append_u64(&db, FB_ADDR, 16, 8, false);
    drv__append(&db, "\n");
    *out_len = db.len_;
    return db.data_;
}
static char *drv__gen_storage(u32 *out_len)
{
    struct drv_buf db = {0, 0, 0};
    drv__append(&db, "driver: ata/ahci/nvme + block lru cache\n");
    for (int d = 0; d < BLKDEV_MAX; d++)
    {
        const struct blk_dev *bd = blk__fetch_dev(d);
        if (!bd)
            continue;
        drv__append(&db, "[blkdev #");
        drv__append_u64(&db, (u64)d, 10, 0, false);
        drv__append(&db, "] ");
        drv__append(&db, bd->name_);
        if (bd->ctrl_[0])
        {
            drv__append(&db, " (");
            drv__append(&db, bd->ctrl_);
            drv__append(&db, ")");
        }
        drv__append(&db, " ");
        drv__append_u64(&db, (bd->total_sects_ * (u64)bd->sect_sz_) / (1024ULL * 1024ULL), 10, 0, false);
        drv__append(&db, " MiB\n");
    }
    struct vfs_mount *mounts[64];
    int mcnt = vfs__fetch_mounts(mounts, 64);
    for (int i = 0; i < mcnt; i++)
    {
        struct vfs_mount *m = mounts[i];
        if (!m || !m->ops_ || !m->ops_->name_)
            continue;
        bool is_ext2 = (strcmp(m->ops_->name_, "ext2") == 0 && m->fs_data_);
        bool is_fat32 = (strcmp(m->ops_->name_, "fat32") == 0 && m->fs_data_);
        if (!is_ext2 && !is_fat32)
            continue;
        const struct blk_dev *bd = blk__fetch_dev(m->drive_);
        drv__append(&db, "\n[drive: ");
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
            drv__append(&db, low);
        }
        else
        {
            drv__append(&db, bd ? bd->name_ : "blk");
        }
        drv__append(&db, "]\nmount:        ");
        drv__append(&db, m->mount_point_);
        drv__append(&db, "\ndev:          ");
        drv__append(&db, bd ? bd->name_ : "blk");
        drv__append(&db, "\nfs:           ");
        drv__append(&db, m->ops_->name_);
        drv__append(&db, "\n");
        if (is_ext2)
        {
            struct ext2_fs_info *fs = (struct ext2_fs_info *)m->fs_data_;
            u64 total_bytes = (u64)fs->sb_.s_blocks_count_ * fs->blk_sz_;
            u32 used_blks = fs->sb_.s_blocks_count_ - fs->sb_.s_free_blocks_count_;
            u32 used_inodes = fs->sb_.s_inodes_count_ - fs->sb_.s_free_inodes_count_;
            drv__append_kv_u64(&db, "blk_sz:       ", fs->blk_sz_);
            drv__append_kv_u64(&db, "total_blks:   ", fs->sb_.s_blocks_count_);
            drv__append_kv_u64(&db, "free_blks:    ", fs->sb_.s_free_blocks_count_);
            drv__append_kv_u64(&db, "used_blks:    ", used_blks);
            drv__append_kv_u64(&db, "total_inodes: ", fs->sb_.s_inodes_count_);
            drv__append_kv_u64(&db, "free_inodes:  ", fs->sb_.s_free_inodes_count_);
            drv__append_kv_u64(&db, "used_inodes:  ", used_inodes);
            drv__append_kv_u64(&db, "total_mb:     ", total_bytes / (1024ULL * 1024ULL));
            char label[17];
            memcpy(label, fs->sb_.s_volume_name_, 16);
            label[16] = '\0';
            drv__append(&db, "label:        ");
            drv__append(&db, label[0] ? label : "(none)");
            drv__append(&db, "\n");
        }
        else
        {
            struct fat32_fs_info *fs = (struct fat32_fs_info *)m->fs_data_;
            u32 clust_bytes = (u32)fs->bpb_.bytes_per_sector_ * fs->bpb_.sectors_per_cluster_;
            u32 used_clust = (fs->total_clusters_ >= fs->free_clusters_) ? (fs->total_clusters_ - fs->free_clusters_) : 0;
            u64 total_bytes = (u64)fs->total_clusters_ * clust_bytes;
            drv__append_kv_u64(&db, "sector_sz:    ", fs->bpb_.bytes_per_sector_);
            drv__append_kv_u64(&db, "clust_sz:     ", clust_bytes);
            drv__append_kv_u64(&db, "total_clust:  ", fs->total_clusters_);
            drv__append_kv_u64(&db, "free_clust:   ", fs->free_clusters_);
            drv__append_kv_u64(&db, "used_clust:   ", used_clust);
            drv__append_kv_u64(&db, "total_mb:     ", total_bytes / (1024ULL * 1024ULL));
            drv__append(&db, "vol_id:       ");
            drv__append_u64(&db, (fs->bpb_.volume_id_ >> 16) & 0xFFFFU, 16, 4, true);
            drv__append(&db, "-");
            drv__append_u64(&db, fs->bpb_.volume_id_ & 0xFFFFU, 16, 4, true);
            char label[12];
            memcpy(label, fs->bpb_.volume_label_, 11);
            label[11] = '\0';
            for (int k = 10; k >= 0 && label[k] == ' '; k--)
                label[k] = '\0';
            drv__append(&db, "\nlabel:        ");
            drv__append(&db, label[0] ? label : "(none)");
            drv__append(&db, "\n");
        }
    }
    *out_len = db.len_;
    return db.data_;
}
static char *drv__gen_sound(u32 *out_len)
{
    struct drv_buf db = {0, 0, 0};
    drv__append(&db, "driver: pc speaker (8254 pit ch2)\n");
    drv__append(&db, "ports:  0x42, 0x43, 0x61\n");
    drv__append(&db, "cmds:   stop | beep | mario | alert | chime | tune:<notes> | <hz> [ms]\n");
    *out_len = db.len_;
    return db.data_;
}
static char *drv__gen_net(u32 *out_len)
{
    struct drv_buf db = {0, 0, 0};
    u8 mac[6] = {0};
    const struct net_dev *nd = netdev__fetch_active();
    drv__append(&db, "driver: ");
    drv__append(&db, (nd && nd->desc_[0]) ? nd->desc_ : "none");
    drv__append(&db, "\n");
    if (!nd || !netdev__fetch_mac(mac))
    {
        drv__append(&db, "link:   down\n");
        *out_len = db.len_;
        return db.data_;
    }
    drv__append(&db, "iface:  ");
    drv__append(&db, nd->name_);
    drv__append(&db, "\nmac:    ");
    for (int i = 0; i < 6; i++)
    {
        drv__append_u64(&db, mac[i], 16, 2, false);
        if (i < 5)
            drv__append(&db, ":");
    }
    drv__append(&db, "\nip:     ");
    drv__append_ip(&db, net__fetch_ip());
    drv__append(&db, "\nmask:   ");
    drv__append_ip(&db, net__fetch_subnet());
    drv__append(&db, "\ngw:     ");
    drv__append_ip(&db, net__fetch_gw());
    drv__append(&db, "\ndns:    ");
    drv__append_ip(&db, net__fetch_dns());
    drv__append(&db, netdev__is_link_up() ? "\nlink:   up\n" : "\nlink:   down\n");
    *out_len = db.len_;
    return db.data_;
}
static char *drv__gen_keyboard(u32 *out_len)
{
    struct kbd_info ki;
    kbd__fetch_info(&ki);
    struct drv_buf db = {0, 0, 0};
    drv__append(&db, "driver: i8042 ps/2 + usb hid boot keyboard\n");
    drv__append(&db, "input:  ");
    drv__append(&db, ki.serial_active_ ? "serial_com1 + kbd\n" : "ps2 / hid\n");
    drv__append(&db, "mods:   shift=");
    drv__append(&db, ki.shift_ ? "1" : "0");
    drv__append(&db, " ctrl=");
    drv__append(&db, ki.ctrl_ ? "1" : "0");
    drv__append(&db, " alt=");
    drv__append(&db, ki.alt_ ? "1" : "0");
    drv__append(&db, " caps=");
    drv__append(&db, ki.caps_ ? "1\n" : "0\n");
    drv__append(&db, "rx_buf: ");
    drv__append_u64(&db, ki.buf_used_, 10, 0, false);
    drv__append(&db, " / ");
    drv__append_u64(&db, ki.buf_cap_, 10, 0, false);
    drv__append(&db, " bytes\n");
    *out_len = db.len_;
    return db.data_;
}
static char *drv__gen_terminal(u32 *out_len)
{
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    console__fetch_winsize(&ws);
    struct termios ti;
    memset(&ti, 0, sizeof(ti));
    console__tcgets(&ti);
    struct drv_buf db = {0, 0, 0};
    drv__append(&db, "driver: triesta vt/serial tty console\n");
    drv__append(&db, "mode:   ");
    drv__append(&db, is_serial_console() ? "serial_com1\n" : ((FB_ADDR && FB_WIDTH && FB_HEIGHT) ? "framebuffer\n" : "headless\n"));
    drv__append(&db, "size:   ");
    drv__append_u64(&db, ws.ws_col, 10, 0, false);
    drv__append(&db, "x");
    drv__append_u64(&db, ws.ws_row, 10, 0, false);
    drv__append(&db, "\nflags:  icanon=");
    drv__append(&db, (ti.c_lflag & ICANON) ? "1" : "0");
    drv__append(&db, " echo=");
    drv__append(&db, (ti.c_lflag & ECHO) ? "1" : "0");
    drv__append(&db, " isig=");
    drv__append(&db, (ti.c_lflag & ISIG) ? "1" : "0");
    drv__append(&db, " icrnl=");
    drv__append(&db, (ti.c_iflag & ICRNL) ? "1" : "0");
    drv__append(&db, " onlcr=");
    drv__append(&db, (ti.c_oflag & ONLCR) ? "1\n" : "0\n");
    *out_len = db.len_;
    return db.data_;
}
static char *drv__gen_pci(u32 *out_len)
{
    struct pci_dev_info devs[64];
    int n = pci__fetch_devs(devs, 64);
    struct drv_buf db = {0, 0, 0};
    drv__append(&db, "driver: pci host bus scanner (cf8/cfc)\n");
    drv__append_kv_u64(&db, "count:  ", (u64)n);
    for (int i = 0; i < n; i++)
    {
        drv__append_u64(&db, devs[i].bus_, 16, 2, false);
        drv__append(&db, ":");
        drv__append_u64(&db, devs[i].slot_, 16, 2, false);
        drv__append(&db, ".");
        drv__append_u64(&db, devs[i].func_, 16, 1, false);
        drv__append(&db, " ");
        drv__append_u64(&db, devs[i].vendor_, 16, 4, false);
        drv__append(&db, ":");
        drv__append_u64(&db, devs[i].device_, 16, 4, false);
        drv__append(&db, " class=");
        drv__append_u64(&db, devs[i].base_class_, 16, 2, false);
        drv__append(&db, ":");
        drv__append_u64(&db, devs[i].sub_class_, 16, 2, false);
        drv__append(&db, ":");
        drv__append_u64(&db, devs[i].prog_if_, 16, 2, false);
        drv__append(&db, " drv=");
        drv__append(&db, devs[i].driver_ ? devs[i].driver_ : "none");
        drv__append(&db, "\n");
    }
    *out_len = db.len_;
    return db.data_;
}
static char *drv__gen_usb(u32 *out_len)
{
    int ctrl_cnt = 0;
    struct xhci_dev_summary devs[32];
    int n = xhci__fetch_info(&ctrl_cnt, devs, 32);
    struct drv_buf db = {0, 0, 0};
    drv__append(&db, "driver: xhci usb host controller\n");
    drv__append_kv_u64(&db, "ctrls:  ", (u64)ctrl_cnt);
    drv__append_kv_u64(&db, "devs:   ", (u64)n);
    for (int i = 0; i < n; i++)
    {
        drv__append(&db, "ctrl=");
        drv__append_u64(&db, devs[i].ctrl_idx_, 10, 0, false);
        drv__append(&db, " port=");
        drv__append_u64(&db, devs[i].port_, 10, 0, false);
        drv__append(&db, " slot=");
        drv__append_u64(&db, devs[i].slot_id_, 10, 0, false);
        drv__append(&db, " speed=");
        drv__append_u64(&db, devs[i].speed_, 10, 0, false);
        drv__append(&db, " class=");
        drv__append(&db, devs[i].is_kbd_ ? "hid-kbd" : (devs[i].is_msc_ ? "mass-storage" : "other"));
        if (devs[i].is_msc_)
        {
            drv__append(&db, " mb=");
            drv__append_u64(&db, (devs[i].sectors_ * (u64)devs[i].sect_sz_) / (1024ULL * 1024ULL), 10, 0, false);
        }
        drv__append(&db, "\n");
    }
    *out_len = db.len_;
    return db.data_;
}
static int drv__write_rtc(u32 sz, const u8 *buf)
{
    int sign = 1;
    int val = 0;
    u32 i = 0;
    while (i < sz && (buf[i] == ' ' || buf[i] == '\t'))
        i++;
    if (i < sz && buf[i] == '+')
        i++;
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
static int drv__write_sound(u32 sz, const u8 *buf)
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
    if (strcmp(p, "stop") == 0)
        sound__stop();
    else if (strcmp(p, "beep") == 0)
        sound__beep(1000, 150);
    else if (strcmp(p, "mario") == 0)
        sound__play_notes("mario");
    else if (strcmp(p, "alert") == 0)
        sound__play_notes("alert");
    else if (strcmp(p, "chime") == 0)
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
        sound__play_notes(p);
    return (int)sz;
}
static int drv__node_read(struct vfs_node *node, u64 off, u32 sz, u8 *out_buf)
{
    if (!node || !node->ptr_ || !out_buf)
        return -err_inval;
    struct drv_file_data *data = (struct drv_file_data *)node->ptr_;
    if (data->kind_ == _drv_null)
        return 0;
    if (data->kind_ == _drv_zero)
    {
        memset(out_buf, 0, sz);
        return (int)sz;
    }
    if (data->kind_ == _drv_random)
    {
        csprng__fetch_bytes(out_buf, sz);
        return (int)sz;
    }
    if (!data->buf_ || off >= data->len_)
        return 0;
    u32 to_copy = sz;
    if (off + to_copy > data->len_)
        to_copy = data->len_ - (u32)off;
    memcpy(out_buf, data->buf_ + off, to_copy);
    return (int)to_copy;
}
static int drv__node_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct drv_file_data *data = (struct drv_file_data *)node->ptr_;
    if (data->kind_ == _drv_rtc)
        return drv__write_rtc(sz, buf);
    if (data->kind_ == _drv_sound)
        return drv__write_sound(sz, buf);
    if (data->kind_ == _drv_null || data->kind_ == _drv_zero || data->kind_ == _drv_random)
        return (int)sz;
    return -err_acces;
}
static void drv__node_close(struct vfs_node *node)
{
    if (node && node->ptr_)
    {
        struct drv_file_data *data = (struct drv_file_data *)node->ptr_;
        if (data->buf_)
            mfree_kern(data->buf_);
        mfree_kern(data);
        node->ptr_ = 0;
    }
}
static int drv__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    (void)mount;
    return 0;
}
static int drv__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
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
    char *content = 0;
    u32 len = 0;
    enum drv_kind kind = _drv_text;
    if (strcmp(name, "rtc") == 0)
    {
        content = drv__gen_rtc(&len);
        kind = _drv_rtc;
    }
    else if (strcmp(name, "screen") == 0)
        content = drv__gen_screen(&len);
    else if (strcmp(name, "storage") == 0)
        content = drv__gen_storage(&len);
    else if (strcmp(name, "sound") == 0)
    {
        content = drv__gen_sound(&len);
        kind = _drv_sound;
    }
    else if (strcmp(name, "net") == 0)
        content = drv__gen_net(&len);
    else if (strcmp(name, "keyboard") == 0)
        content = drv__gen_keyboard(&len);
    else if (strcmp(name, "terminal") == 0)
        content = drv__gen_terminal(&len);
    else if (strcmp(name, "pci") == 0)
        content = drv__gen_pci(&len);
    else if (strcmp(name, "usb") == 0)
        content = drv__gen_usb(&len);
    else if (strcmp(name, "zero") == 0)
        kind = _drv_zero;
    else if (strcmp(name, "null") == 0)
        kind = _drv_null;
    else if (strcmp(name, "random") == 0)
        kind = _drv_random;
    else
        return -err_noent;
    if (!content && kind != _drv_zero && kind != _drv_null && kind != _drv_random)
        return -err_nomem;
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
    {
        if (content)
            mfree_kern(content);
        return -err_nomem;
    }
    memset(node, 0, sizeof(struct vfs_node));
    struct drv_file_data *data = (struct drv_file_data *)malloc_kern(sizeof(struct drv_file_data));
    if (!data)
    {
        if (content)
            mfree_kern(content);
        mfree_kern(node);
        return -err_nomem;
    }
    data->buf_ = content;
    data->len_ = len;
    data->kind_ = kind;
    strncpy(node->name_, name, 255);
    node->size_ = len;
    if (kind == _drv_zero || kind == _drv_null || kind == _drv_random)
        node->mode_ = 0020666U;
    else if (kind == _drv_text)
        node->mode_ = 0100444U;
    else
        node->mode_ = 0020644U;
    node->refcount_ = 1;
    node->read_ = drv__node_read;
    node->write_ = drv__node_write;
    node->close_ = drv__node_close;
    node->ptr_ = data;
    *out_node = node;
    return 0;
}
static int drv__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    (void)mount;
    if (!entries || max_entries <= 0)
        return -err_inval;
    const char *name = path ? path : "";
    while (name[0] == '/')
        name++;
    if (name[0] != '\0')
        return -err_notdir;
    int count = (max_entries < DRV_NODE_CNT) ? max_entries : DRV_NODE_CNT;
    for (int i = 0; i < count; i++)
    {
        strncpy(entries[i].name_, drv_nodes__[i], 63);
        entries[i].name_[63] = '\0';
        entries[i].size_ = 0;
        entries[i].is_dir_ = false;
    }
    return count;
}
static int drv__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!path || !out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(*out_st));
    const char *name = path;
    while (name[0] == '/')
        name++;
    if (name[0] == '\0')
    {
        out_st->is_dir_ = 1;
        out_st->mode_ = 0040555U;
        return 0;
    }
    for (int i = 0; i < DRV_NODE_CNT; i++)
    {
        if (strcmp(name, drv_nodes__[i]) == 0)
        {
            out_st->is_dir_ = 0;
            if (strcmp(name, "zero") == 0 || strcmp(name, "null") == 0 || strcmp(name, "random") == 0)
                out_st->mode_ = 0020666U;
            else if (strcmp(name, "rtc") == 0 || strcmp(name, "sound") == 0)
                out_st->mode_ = 0020644U;
            else
                out_st->mode_ = 0100444U;
            return 0;
        }
    }
    return -err_noent;
}
struct vfs_fs_ops driver_fs_ops__ =
{
    .name_ = "driverfs",
    .mount_ = drv__mount,
    .open_node_ = drv__open_node,
    .readdir_ = drv__readdir,
    .mkdir_ = 0,
    .unlink_ = 0,
    .rename_ = 0,
    .stat_ = drv__stat
};

// end