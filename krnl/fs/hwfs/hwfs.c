// hwfs.c
// last updated: 21/12/2026
#include "hwfs_internal.h"
#include "core/task.h"
#include "posix/errno.h"
#include "posix/fcntl.h"
#include "dlib/string.h"
#include "mm/heap.h"
struct hw_file_data
{
    char *buf_;
    u32 len_;
    hw_write_fn write_fn_;
    char sub_[192];
};
int hw__strcasecmp(const char *a, const char *b)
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
void hw__buf_app(struct hw_buf *hb, const char *s)
{
    if (!hb || !s)
        return;
    u32 slen = (u32)strlen(s);
    if (hb->len_ + slen + 1 > hb->cap_)
    {
        u32 ncap = hb->cap_ ? hb->cap_ * 2 : 256U;
        while (ncap < hb->len_ + slen + 1)
            ncap *= 2;
        char *nb = (char *)malloc_kern(ncap);
        if (!nb)
            return;
        if (hb->data_)
        {
            memcpy(nb, hb->data_, hb->len_);
            mfree_kern(hb->data_);
        }
        hb->data_ = nb;
        hb->cap_ = ncap;
    }
    memcpy(hb->data_ + hb->len_, s, slen);
    hb->len_ += slen;
    hb->data_[hb->len_] = '\0';
}
void hw__buf_u64(struct hw_buf *hb, u64 v, int base, int pad, bool up)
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
    hw__buf_app(hb, out);
}
void hw__buf_ip(struct hw_buf *hb, u32 ip)
{
    hw__buf_u64(hb, ip & 0xFFU, 10, 0, false);
    hw__buf_app(hb, ".");
    hw__buf_u64(hb, (ip >> 8) & 0xFFU, 10, 0, false);
    hw__buf_app(hb, ".");
    hw__buf_u64(hb, (ip >> 16) & 0xFFU, 10, 0, false);
    hw__buf_app(hb, ".");
    hw__buf_u64(hb, (ip >> 24) & 0xFFU, 10, 0, false);
}
int hw__parse_ip(const char *s, u32 *out_ip)
{
    if (!s || !out_ip)
        return -err_inval;
    while (*s == ' ' || *s == '\t')
        s++;
    u32 oct[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4; i++)
    {
        if (*s < '0' || *s > '9')
            return -err_inval;
        u32 v = 0;
        while (*s >= '0' && *s <= '9')
        {
            v = v * 10U + (u32)(*s - '0');
            if (v > 255U)
                return -err_inval;
            s++;
        }
        oct[i] = v;
        if (i < 3)
        {
            if (*s != '.')
                return -err_inval;
            s++;
        }
    }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    if (*s != '\0')
        return -err_inval;
    *out_ip = (oct[3] << 24) | (oct[2] << 16) | (oct[1] << 8) | oct[0];
    return 0;
}
int hw__add_dir_hdr(struct vfs_dirent *entries, int max_entries)
{
    int cnt = 0;
    hw__add_ent(entries, max_entries, &cnt, ".", true);
    hw__add_ent(entries, max_entries, &cnt, "..", true);
    return cnt;
}
void hw__add_ent(struct vfs_dirent *entries, int max_entries, int *io_cnt, const char *name, bool is_dir)
{
    if (!entries || !io_cnt || *io_cnt >= max_entries || !name)
        return;
    strncpy(entries[*io_cnt].name_, name, sizeof(entries[*io_cnt].name_) - 1);
    entries[*io_cnt].name_[sizeof(entries[*io_cnt].name_) - 1] = '\0';
    entries[*io_cnt].is_dir_ = is_dir;
    entries[*io_cnt].size_ = 0;
    (*io_cnt)++;
}
static void split_hw_path(const char *path, char *out_top, int top_cap, const char **out_sub)
{
    while (path && *path == '/')
        path++;
    int i = 0;
    while (path && path[i] && path[i] != '/' && i + 1 < top_cap)
    {
        out_top[i] = path[i];
        i++;
    }
    out_top[i] = '\0';
    const char *rest = path ? (path + i) : "";
    while (*rest == '/')
        rest++;
    *out_sub = rest;
}
static int hw_file_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct hw_file_data *hd = (struct hw_file_data *)node->ptr_;
    if (!hd->buf_ || off >= hd->len_)
        return 0;
    u32 rem = hd->len_ - (u32)off;
    u32 take = (sz < rem) ? sz : rem;
    memcpy(buf, hd->buf_ + off, take);
    return (int)take;
}
static int hw_file_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf)
        return -err_inval;
    struct hw_file_data *hd = (struct hw_file_data *)node->ptr_;
    if (!hd->write_fn_)
        return -err_acces;
    return hd->write_fn_(hd->sub_, buf, sz);
}
static void hw_file_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct hw_file_data *hd = (struct hw_file_data *)node->ptr_;
    if (hd->buf_)
        mfree_kern(hd->buf_);
    mfree_kern(hd);
    node->ptr_ = 0;
}
static int hw_dispatch_stat(const char *top, const char *sub, struct stat *st, hw_write_fn *out_wr)
{
    if (out_wr)
        *out_wr = 0;
    memset(st, 0, sizeof(*st));
    if (top[0] == '\0')
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    if (hw__strcasecmp(top, "cpu") == 0)
        return hwfs__cpu_stat(sub, st);
    if (hw__strcasecmp(top, "pci") == 0)
        return hwfs__pci_stat(sub, st);
    if (hw__strcasecmp(top, "block") == 0)
        return hwfs__blk_stat(sub, st, out_wr);
    if (hw__strcasecmp(top, "net") == 0)
        return hwfs__net_stat(sub, st, out_wr);
    if (hw__strcasecmp(top, "screen") == 0)
        return hwfs__screen_stat(sub, st);
    if (hw__strcasecmp(top, "power") == 0)
        return hwfs__power_stat(sub, st, out_wr);
    if (hw__strcasecmp(top, "kernel") == 0)
        return hwfs__kern_stat(sub, st, out_wr);
    return -err_noent;
}
static int hw_dispatch_read(const char *top, const char *sub, struct hw_buf *hb)
{
    if (hw__strcasecmp(top, "cpu") == 0)
        return hwfs__cpu_read(sub, hb);
    if (hw__strcasecmp(top, "pci") == 0)
        return hwfs__pci_read(sub, hb);
    if (hw__strcasecmp(top, "block") == 0)
        return hwfs__blk_read(sub, hb);
    if (hw__strcasecmp(top, "net") == 0)
        return hwfs__net_read(sub, hb);
    if (hw__strcasecmp(top, "screen") == 0)
        return hwfs__screen_read(sub, hb);
    if (hw__strcasecmp(top, "power") == 0)
        return hwfs__power_read(sub, hb);
    if (hw__strcasecmp(top, "kernel") == 0)
        return hwfs__kern_read(sub, hb);
    return -err_noent;
}
static int hwfs__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    mount->fs_data_ = (void *)1;
    return 0;
}
static int hwfs__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    (void)mount;
    if (!path || !out_node)
        return -err_inval;
    char top[64];
    const char *sub = "";
    split_hw_path(path, top, sizeof(top), &sub);
    struct stat st;
    hw_write_fn wfn = 0;
    int rc = hw_dispatch_stat(top, sub, &st, &wfn);
    if (rc != 0)
        return rc;
    if (st.is_dir_)
    {
        if (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND))
            return -err_isdir;
        struct vfs_node *dnode = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
        if (!dnode)
            return -err_nomem;
        memset(dnode, 0, sizeof(*dnode));
        strncpy(dnode->name_, sub[0] ? sub : (top[0] ? top : "/"), sizeof(dnode->name_) - 1);
        dnode->mode_ = st.mode_ ? st.mode_ : 0040555U;
        dnode->refcount_ = 1;
        *out_node = dnode;
        return 0;
    }
    if ((flags & (O_WRONLY | O_RDWR)) != 0)
    {
        if (!wfn || (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0))
            return -err_acces;
    }
    struct hw_buf hb = {0, 0, 0};
    if ((flags & 3) != O_WRONLY)
    {
        rc = hw_dispatch_read(top, sub, &hb);
        if (rc != 0)
        {
            if (hb.data_)
                mfree_kern(hb.data_);
            return rc;
        }
    }
    struct hw_file_data *hd = (struct hw_file_data *)malloc_kern(sizeof(struct hw_file_data));
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!hd || !node)
    {
        if (hb.data_)
            mfree_kern(hb.data_);
        if (hd)
            mfree_kern(hd);
        if (node)
            mfree_kern(node);
        return -err_nomem;
    }
    memset(hd, 0, sizeof(*hd));
    hd->buf_ = hb.data_;
    hd->len_ = hb.len_;
    hd->write_fn_ = wfn;
    strncpy(hd->sub_, sub, sizeof(hd->sub_) - 1);
    memset(node, 0, sizeof(*node));
    strncpy(node->name_, sub[0] ? sub : top, sizeof(node->name_) - 1);
    node->size_ = hb.len_;
    node->mode_ = st.mode_;
    node->read_ = hw_file_read;
    node->write_ = wfn ? hw_file_write : 0;
    node->close_ = hw_file_close;
    node->ptr_ = hd;
    *out_node = node;
    return 0;
}
static int hwfs__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    (void)mount;
    if (!entries || max_entries <= 0)
        return -err_inval;
    char top[64];
    const char *sub = "";
    split_hw_path(path ? path : "", top, sizeof(top), &sub);
    if (top[0] == '\0')
    {
        static const char *const dirs[] = {
            "cpu", "pci", "block", "net", "screen", "power", "kernel"};
        int cnt = hw__add_dir_hdr(entries, max_entries);
        for (u32 i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
            hw__add_ent(entries, max_entries, &cnt, dirs[i], true);
        return cnt;
    }
    if (hw__strcasecmp(top, "cpu") == 0)
        return hwfs__cpu_readdir(sub, entries, max_entries);
    if (hw__strcasecmp(top, "pci") == 0)
        return hwfs__pci_readdir(sub, entries, max_entries);
    if (hw__strcasecmp(top, "block") == 0)
        return hwfs__blk_readdir(sub, entries, max_entries);
    if (hw__strcasecmp(top, "net") == 0)
        return hwfs__net_readdir(sub, entries, max_entries);
    if (hw__strcasecmp(top, "screen") == 0)
        return hwfs__screen_readdir(sub, entries, max_entries);
    if (hw__strcasecmp(top, "power") == 0)
        return hwfs__power_readdir(sub, entries, max_entries);
    if (hw__strcasecmp(top, "kernel") == 0)
        return hwfs__kern_readdir(sub, entries, max_entries);
    return -err_noent;
}
static int hwfs__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!path || !out_st)
        return -err_inval;
    char top[64];
    const char *sub = "";
    split_hw_path(path, top, sizeof(top), &sub);
    return hw_dispatch_stat(top, sub, out_st, 0);
}
struct vfs_fs_ops hw_fs_ops__ = {
    .name_ = "hwfs",
    .mount_ = hwfs__mount,
    .open_node_ = hwfs__open_node,
    .readdir_ = hwfs__readdir,
    .mkdir_ = 0,
    .unlink_ = 0,
    .rename_ = 0,
    .stat_ = hwfs__stat};

// end