// hwfs_blk.c
// last updated: 06/12/2026
#include "hwfs_internal.h"
#include "posix/errno.h"
#include "drivers/bcache.h"
#include "drivers/blkdev.h"
static const char *const blk_leaves__[] = {"size", "sector_size", "controller", "partition", "efi_esp", "drive_num", "flush"};
static int find_blk_by_name(const char *name)
{
    for (int d = 0; d < BLKDEV_MAX; d++)
    {
        const struct blk_dev *bd = blk__fetch_dev(d);
        if (bd && hw__strcasecmp(bd->name_, name) == 0)
            return d;
    }
    return -1;
}
static bool split_blk_sub(const char *sub, char *out_dev, int cap, const char **out_leaf)
{
    if (!sub || !sub[0])
        return false;
    int i = 0;
    while (sub[i] && sub[i] != '/' && i + 1 < cap)
    {
        out_dev[i] = sub[i];
        i++;
    }
    out_dev[i] = '\0';
    const char *rest = sub + i;
    while (*rest == '/')
        rest++;
    *out_leaf = rest;
    return true;
}
static bool is_blk_leaf(const char *leaf)
{
    for (u32 i = 0; i < sizeof(blk_leaves__) / sizeof(blk_leaves__[0]); i++)
    {
        if (hw__strcasecmp(leaf, blk_leaves__[i]) == 0)
            return true;
    }
    return false;
}
int hwfs__blk_read(const char *sub, struct hw_buf *out)
{
    char dname[32];
    const char *leaf = "";
    if (!split_blk_sub(sub, dname, sizeof(dname), &leaf) || !leaf[0])
        return -err_noent;
    int d = find_blk_by_name(dname);
    if (d < 0)
        return -err_noent;
    const struct blk_dev *bd = blk__fetch_dev(d);
    if (!bd)
        return -err_noent;
    if (hw__strcasecmp(leaf, "size") == 0)
    {
        hw__buf_u64(out, bd->total_sects_ * (u64)bd->sect_sz_, 10, 0, false);
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "sector_size") == 0)
    {
        hw__buf_u64(out, bd->sect_sz_, 10, 0, false);
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "controller") == 0)
    {
        hw__buf_app(out, bd->ctrl_[0] ? bd->ctrl_ : "unknown");
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "partition") == 0)
    {
        hw__buf_app(out, bd->is_part_ ? "1\n" : "0\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "efi_esp") == 0)
    {
        hw__buf_app(out, bd->is_efi_esp_ ? "1\n" : "0\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "drive_num") == 0)
    {
        hw__buf_u64(out, (u64)d, 10, 0, false);
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(leaf, "flush") == 0)
    {
        hw__buf_app(out, "0\n");
        return 0;
    }
    return -err_noent;
}
int hwfs__blk_write(const char *sub, const u8 *buf, u32 sz)
{
    (void)buf;
    char dname[32];
    const char *leaf = "";
    if (!split_blk_sub(sub, dname, sizeof(dname), &leaf))
        return -err_noent;
    int d = find_blk_by_name(dname);
    if (d < 0)
        return -err_noent;
    if (hw__strcasecmp(leaf, "flush") != 0)
        return -err_acces;
    bcache__flush_drive(d);
    blk__flush(d);
    return (int)sz;
}
int hwfs__blk_stat(const char *sub, struct stat *st, hw_write_fn *out_wr)
{
    if (!sub || sub[0] == '\0')
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    char dname[32];
    const char *leaf = "";
    if (!split_blk_sub(sub, dname, sizeof(dname), &leaf))
        return -err_noent;
    if (find_blk_by_name(dname) < 0)
        return -err_noent;
    if (!leaf[0])
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    if (!is_blk_leaf(leaf))
        return -err_noent;
    st->is_dir_ = 0;
    if (hw__strcasecmp(leaf, "flush") == 0)
    {
        st->mode_ = 0100644U;
        if (out_wr)
            *out_wr = hwfs__blk_write;
    }
    else
    {
        st->mode_ = 0100444U;
    }
    return 0;
}
int hwfs__blk_readdir(const char *sub, struct vfs_dirent *entries, int max_entries)
{
    if (!sub || sub[0] == '\0')
    {
        int cnt = hw__add_dir_hdr(entries, max_entries);
        for (int d = 0; d < BLKDEV_MAX; d++)
        {
            const struct blk_dev *bd = blk__fetch_dev(d);
            if (bd && bd->name_[0])
                hw__add_ent(entries, max_entries, &cnt, bd->name_, true);
        }
        return cnt;
    }
    char dname[32];
    const char *leaf = "";
    split_blk_sub(sub, dname, sizeof(dname), &leaf);
    if (find_blk_by_name(dname) < 0)
        return -err_noent;
    if (leaf[0] != '\0')
        return is_blk_leaf(leaf) ? -err_notdir : -err_noent;
    int cnt = hw__add_dir_hdr(entries, max_entries);
    for (u32 i = 0; i < sizeof(blk_leaves__) / sizeof(blk_leaves__[0]); i++)
        hw__add_ent(entries, max_entries, &cnt, blk_leaves__[i], false);
    return cnt;
}

// end