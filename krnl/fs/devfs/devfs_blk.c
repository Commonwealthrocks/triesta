// devfs_blk.c
// last updated: 06/12/2026
#include "devfs_internal.h"
#include "core/task.h"
#include "posix/errno.h"
#include "posix/termios.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "drivers/blkdev.h"
#include "drivers/loop.h"
#include "mm/heap.h"
static bool is_loop_name(const char *name)
{
    return (name && (name[0] == 'l' || name[0] == 'L') && (name[1] == 'o' || name[1] == 'O') && (name[2] == 'o' || name[2] == 'O') && (name[3] == 'p' || name[3] == 'P') && name[4] >= '0' && name[4] <= '7' && name[5] == '\0');
}
static int find_blk_drive(const char *name)
{
    if (!name || !name[0])
        return -1;
    for (int i = 0; i < BLKDEV_MAX; i++)
    {
        const struct blk_dev *bd = blk__fetch_dev(i);
        if (bd && devfs__strcasecmp(bd->name_, name) == 0)
            return i;
    }
    return -1;
}
static int dev_loop_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    if (!node || !buf)
        return -err_inval;
    return loop__read((int)(node->inode_ & 0xFFU), off, buf, sz);
}
static int dev_loop_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    if (!node || !buf)
        return -err_inval;
    return loop__write((int)(node->inode_ & 0xFFU), off, buf, sz);
}
static int dev_blk_xfer(int drive, u64 off, u32 sz, u8 *rd_buf, const u8 *wr_buf)
{
    const struct blk_dev *bd = blk__fetch_dev(drive);
    if (!bd || bd->sect_sz_ == 0 || bd->total_sects_ == 0)
        return -err_nxio;
    if (sz == 0)
        return 0;
    if (rd_buf)
        bcache__flush_drive(drive);
    u64 sect_sz = (u64)bd->sect_sz_;
    u64 dev_bytes = bd->total_sects_ * sect_sz;
    if (off >= dev_bytes)
        return 0;
    u64 avail_bytes = dev_bytes - off;
    u32 want = (u64)sz > avail_bytes ? (u32)avail_bytes : sz;
    u8 *sec_tmp = (u8 *)malloc_kern((usize)sect_sz);
    if (!sec_tmp)
        return -err_nomem;
    u32 done = 0;
    int rc = 0;
    while (done < want)
    {
        u64 cur = off + (u64)done;
        u64 lba = cur / sect_sz;
        u32 in_sec = (u32)(cur % sect_sz);
        u32 step = (u32)(sect_sz - (u64)in_sec);
        if (step > want - done)
            step = want - done;
        if (in_sec == 0 && step == (u32)sect_sz)
        {
            if (wr_buf)
                rc = blk__write_sects(drive, lba, 1U, wr_buf + done);
            else
                rc = blk__read_sects(drive, lba, 1U, rd_buf + done, false);
            if (rc != 0)
                goto cleanup;
        }
        else
        {
            rc = blk__read_sects(drive, lba, 1U, sec_tmp, false);
            if (rc != 0)
                goto cleanup;
            if (wr_buf)
            {
                memcpy(sec_tmp + in_sec, wr_buf + done, step);
                rc = blk__write_sects(drive, lba, 1U, sec_tmp);
                if (rc != 0)
                    goto cleanup;
            }
            else
            {
                memcpy(rd_buf + done, sec_tmp + in_sec, step);
            }
        }
        done += step;
    }
    if (wr_buf && done > 0)
    {
        blk__flush(drive);
        bcache__invalidate_drive(drive);
    }
cleanup:
    mfree_kern(sec_tmp);
    return (done > 0) ? (int)done : rc;
}
static int dev_blk_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    if (!node || !buf)
        return -err_inval;
    int drive = (int)(u64)node->ptr_;
    return dev_blk_xfer(drive, off, sz, buf, 0);
}
static int dev_blk_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    if (!node || !buf)
        return -err_inval;
    int drive = (int)(u64)node->ptr_;
    return dev_blk_xfer(drive, off, sz, 0, buf);
}
static void dev_blk_close(struct vfs_node *node)
{
    (void)node;
}
static int dev_blk_ioctl(struct vfs_node *node, u64 req, void *arg)
{
    if (!node)
        return -err_inval;
    int drive = (int)(u64)node->ptr_;
    const struct blk_dev *bd = blk__fetch_dev(drive);
    if (!bd)
        return -err_nxio;
    if (req == BLKGETSIZE64)
    {
        if (!arg)
            return -err_fault;
        *(u64 *)arg = bd->total_sects_ * (u64)bd->sect_sz_;
        return 0;
    }
    if (req == BLKSSZGET)
    {
        if (!arg)
            return -err_fault;
        *(int *)arg = (int)bd->sect_sz_;
        return 0;
    }
    if (req == BLKFLSBUF)
    {
        bcache__flush_drive(drive);
        blk__flush(drive);
        bcache__invalidate_drive(drive);
        return 0;
    }
    if (req == BLKRRPART)
    {
        if (bd->is_part_)
            return -err_inval;
        if (is_vfs_blk_mounted(drive))
            return -err_busy;
        return blk__rescan(drive);
    }
    return -err_notty;
}
static int dev_loop_ioctl(struct vfs_node *node, u64 req, void *arg)
{
    if (!node)
        return -err_inval;
    int minor = (int)(node->inode_ & 0xFFU);
    if (req == LOOP_SET_FILE)
    {
        if (!arg)
            return -err_fault;
        int rc = loop__attach(minor, (const char *)arg);
        if (rc == 0)
        {
            u64 lsz = 0;
            if (loop__fetch_sz(minor, &lsz) == 0)
                node->size_ = lsz;
        }
        return rc;
    }
    if (req == LOOP_SET_FD)
    {
        int rc = loop__attach_fd(minor, (int)(u64)arg);
        if (rc == 0)
        {
            u64 lsz = 0;
            if (loop__fetch_sz(minor, &lsz) == 0)
                node->size_ = lsz;
        }
        return rc;
    }
    if (req == LOOP_CLR_FD)
    {
        int rc = loop__detach(minor);
        if (rc == 0)
            node->size_ = 0;
        return rc;
    }
    if (req == LOOP_GET_INFO)
    {
        if (!arg)
            return -err_fault;
        return loop__fetch_info(minor, (struct loop_info_data *)arg);
    }
    if (req == BLKGETSIZE64)
    {
        if (!arg)
            return -err_fault;
        u64 lsz = 0;
        if (loop__fetch_sz(minor, &lsz) != 0)
            lsz = 0;
        *(u64 *)arg = lsz;
        return 0;
    }
    if (req == BLKSSZGET)
    {
        if (!arg)
            return -err_fault;
        *(int *)arg = 512;
        return 0;
    }
    if (req == BLKFLSBUF)
    {
        int bdrv = loop__fetch_blk_drive(minor);
        if (bdrv >= 0)
        {
            bcache__flush_drive(bdrv);
            blk__flush(bdrv);
            bcache__invalidate_drive(bdrv);
        }
        return 0;
    }
    if (req == BLKRRPART)
    {
        int bdrv = loop__fetch_blk_drive(minor);
        if (bdrv < 0)
            return -err_nodev;
        if (is_vfs_blk_mounted(bdrv))
            return -err_busy;
        return blk__rescan(bdrv);
    }
    return -err_notty;
}
int devfs__blk_open(const char *name, int flags, struct vfs_node **out_node)
{
    (void)flags;
    if (!name || !out_node)
        return -err_inval;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        return -err_acces;
    if (is_loop_name(name))
    {
        int minor = name[4] - '0';
        struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
        if (!node)
            return -err_nomem;
        memset(node, 0, sizeof(struct vfs_node));
        strcpy(node->name_, name);
        node->inode_ = (u32)minor;
        node->mode_ = 0060660U;
        u64 lsz = 0;
        if (loop__fetch_sz(minor, &lsz) == 0)
            node->size_ = lsz;
        node->read_ = dev_loop_read;
        node->write_ = dev_loop_write;
        node->close_ = dev_blk_close;
        node->ioctl_ = dev_loop_ioctl;
        *out_node = node;
        return 0;
    }
    int drive = find_blk_drive(name);
    if (drive < 0)
        return -err_noent;
    const struct blk_dev *bd = blk__fetch_dev(drive);
    if (!bd)
        return -err_noent;
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return -err_nomem;
    memset(node, 0, sizeof(struct vfs_node));
    strncpy(node->name_, bd->name_, sizeof(node->name_) - 1);
    u64 bytes = bd->total_sects_ * (u64)bd->sect_sz_;
    node->size_ = bytes;
    node->inode_ = (u32)(0x1000U + drive);
    node->mode_ = 0060660U;
    node->read_ = dev_blk_read;
    node->write_ = dev_blk_write;
    node->close_ = dev_blk_close;
    node->ioctl_ = dev_blk_ioctl;
    node->ptr_ = (void *)(u64)drive;
    *out_node = node;
    return 0;
}
int devfs__blk_stat(const char *name, struct stat *out_st)
{
    if (!name || !out_st)
        return -err_inval;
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
    int drive = find_blk_drive(name);
    if (drive < 0)
        return -err_noent;
    const struct blk_dev *bd = blk__fetch_dev(drive);
    if (!bd)
        return -err_noent;
    u64 bytes = bd->total_sects_ * (u64)bd->sect_sz_;
    out_st->is_dir_ = 0;
    out_st->mode_ = 0060660U;
    out_st->size_ = (bytes > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (u32)bytes;
    out_st->st_ino_ = (u32)(0x1000U + drive);
    return 0;
}
void devfs__blk_readdir(struct vfs_dirent *entries, int max_entries, int *io_count)
{
    if (!entries || !io_count)
        return;
    for (int d = 0; d < BLKDEV_MAX && *io_count < max_entries; d++)
    {
        const struct blk_dev *bd = blk__fetch_dev(d);
        if (!bd || !bd->name_[0] || is_loop_name(bd->name_))
            continue;
        strncpy(entries[*io_count].name_, bd->name_, sizeof(entries[*io_count].name_) - 1);
        entries[*io_count].name_[sizeof(entries[*io_count].name_) - 1] = '\0';
        u64 bytes = bd->total_sects_ * (u64)bd->sect_sz_;
        entries[*io_count].size_ = (bytes > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (u32)bytes;
        entries[*io_count].is_dir_ = false;
        (*io_count)++;
    }
    for (int i = 0; i < MAX_LOOP_DEVICES && *io_count < max_entries; i++)
    {
        char lname[8];
        strcpy(lname, "loop0");
        lname[4] = (char)('0' + i);
        strcpy(entries[*io_count].name_, lname);
        u64 lsz = 0;
        entries[*io_count].size_ = (loop__fetch_sz(i, &lsz) == 0) ? (u32)lsz : 0U;
        entries[*io_count].is_dir_ = false;
        (*io_count)++;
    }
}

// end