// loop.c
// last updated: 26/12/2026
#include "drivers/loop.h"
#include "drivers/bcache.h"
#include "drivers/blkdev.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "posix/errno.h"
static struct loop_dev loop_devs__[MAX_LOOP_DEVICES];
static int loop__blk_read(void *ctx, u64 lba, u32 cnt, u8 *buf, bool is_contig)
{
    (void)is_contig;
    int minor = (int)(u64)ctx;
    u64 off = lba * 512ULL;
    u32 bytes = cnt * 512U;
    u32 done = 0;
    while (done < bytes)
    {
        int n = loop__read(minor, off + (u64)done, buf + done, bytes - done);
        if (n < 0)
            return n;
        if (n == 0)
        {
            memset(buf + done, 0, bytes - done);
            break;
        }
        done += (u32)n;
    }
    return 0;
}
static int loop__blk_write(void *ctx, u64 lba, u32 cnt, const u8 *buf, bool is_contig)
{
    (void)is_contig;
    int minor = (int)(u64)ctx;
    u64 off = lba * 512ULL;
    u32 bytes = cnt * 512U;
    u32 done = 0;
    while (done < bytes)
    {
        int n = loop__write(minor, off + (u64)done, buf + done, bytes - done);
        if (n < 0)
            return n;
        if (n == 0)
            return -err_io;
        done += (u32)n;
    }
    return 0;
}
static void loop__blk_flush(void *ctx)
{
    (void)ctx;
    bcache__flush();
}
void loop__init(void)
{
    for (int i = 0; i < MAX_LOOP_DEVICES; i++)
    {
        loop_devs__[i].is_active_ = false;
        loop_devs__[i].is_attaching_ = false;
        loop_devs__[i].minor_ = i;
        loop_devs__[i].blk_drive_ = -1;
        loop_devs__[i].is_ro_ = false;
        loop_devs__[i].backing_file_[0] = '\0';
        loop_devs__[i].backing_node_ = 0;
        loop_devs__[i].sz_ = 0;
        dev_lock__init(&loop_devs__[i].lock_);
    }
}
static int loop__register_blk(int minor, u64 sz)
{
    char name[16];
    strcpy(name, "loop0");
    name[4] = (char)('0' + minor);
    u64 sects = sz / 512ULL;
    return blk__register(-1, name, "loop", sects, 512U, loop__blk_read, loop__blk_write, loop__blk_flush, (void *)(u64)minor);
}
static int loop__attach_node(int minor, struct vfs_node *node, const char *path_str, u64 sz, bool is_ro)
{
    struct loop_dev *dev = &loop_devs__[minor];
    dev_lock__acq(&dev->lock_);
    if (dev->is_active_ || dev->is_attaching_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_busy;
    }
    strncpy(dev->backing_file_, path_str ? path_str : "", sizeof(dev->backing_file_) - 1);
    dev->backing_file_[sizeof(dev->backing_file_) - 1] = '\0';
    dev->backing_node_ = node;
    dev->sz_ = sz;
    dev->is_ro_ = is_ro;
    dev->blk_drive_ = -1;
    dev->is_attaching_ = true;
    dev->is_active_ = true;
    dev_lock__rel(&dev->lock_);
    int bdrv = loop__register_blk(minor, sz);
    if (bdrv < 0)
    {
        dev_lock__acq(&dev->lock_);
        dev->is_attaching_ = false;
        dev->is_active_ = false;
        dev->backing_node_ = 0;
        dev->backing_file_[0] = '\0';
        dev->sz_ = 0;
        dev->is_ro_ = false;
        dev_lock__rel(&dev->lock_);
        return -err_nospc;
    }
    dev_lock__acq(&dev->lock_);
    dev->blk_drive_ = bdrv;
    dev->is_attaching_ = false;
    dev_lock__rel(&dev->lock_);
    return 0;
}
int loop__attach(int minor, const char *file_path)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES || !file_path || !file_path[0])
        return -err_inval;
    char canon[256];
    int cres = vfs__resolve_canon(file_path, true, canon, sizeof(canon));
    if (cres != 0)
        return cres;
    struct stat st;
    if (vfs__stat_abs(canon, &st) != 0)
        return -err_noent;
    if (st.is_dir_ || (st.mode_ & 0170000U) == 0040000U)
        return -err_isdir;
    if ((st.mode_ & 0170000U) != 0100000U)
        return -err_inval;
    bool is_ro = false;
    struct vfs_node *node = vfs__open_node_abs(canon, O_RDWR);
    if (!node)
    {
        node = vfs__open_node_abs(canon, O_RDONLY);
        is_ro = true;
    }
    if (!node)
        return -err_noent;
    if ((node->mode_ & 0170000U) != 0100000U)
    {
        vfs__rel_node(node);
        return -err_inval;
    }
    u64 sz = node->size_ ? node->size_ : (u64)st.size_;
    int rc = loop__attach_node(minor, node, canon, sz, is_ro);
    if (rc != 0)
        vfs__rel_node(node);
    return rc;
}
int loop__attach_fd(int minor, int fd)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES)
        return -err_inval;
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if ((node->mode_ & 0170000U) != 0100000U || node->is_pty_ || node->is_socket_ || !node->read_)
    {
        vfs__rel_node(node);
        return -err_inval;
    }
    bool is_ro = ((node->flags_ & (O_WRONLY | O_RDWR)) == 0) || !node->write_;
    u64 sz = node->size_;
    const char *pstr = (node->vfs_path_ && node->vfs_path_[0]) ? node->vfs_path_ : node->name_;
    int rc = loop__attach_node(minor, node, pstr, sz, is_ro);
    if (rc != 0)
        vfs__rel_node(node);
    return rc;
}
int loop__detach(int minor)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES)
        return -err_inval;
    struct loop_dev *dev = &loop_devs__[minor];
    dev_lock__acq(&dev->lock_);
    if (!dev->is_active_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_nodev;
    }
    if (dev->is_attaching_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_busy;
    }
    int bdrv = dev->blk_drive_;
    dev_lock__rel(&dev->lock_);
    if (bdrv >= 0)
    {
        if (is_vfs_blk_mounted(bdrv))
            return -err_busy;
        bcache__flush_drive(bdrv);
    }
    dev_lock__acq(&dev->lock_);
    if (!dev->is_active_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_nodev;
    }
    if (dev->is_attaching_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_busy;
    }
    bdrv = dev->blk_drive_;
    if (bdrv >= 0 && is_vfs_blk_mounted(bdrv))
    {
        dev_lock__rel(&dev->lock_);
        return -err_busy;
    }
    struct vfs_node *old_node = dev->backing_node_;
    dev->backing_node_ = 0;
    dev->backing_file_[0] = '\0';
    dev->sz_ = 0;
    dev->is_ro_ = false;
    dev->blk_drive_ = -1;
    dev->is_active_ = false;
    dev_lock__rel(&dev->lock_);
    if (bdrv >= 0)
    {
        bcache__invalidate_drive(bdrv);
        blk__unregister(bdrv);
    }
    if (old_node)
        vfs__rel_node(old_node);
    return 0;
}
int loop__read(int minor, u64 off, u8 *buf, u32 sz)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES || !buf || sz == 0)
        return -err_inval;
    struct loop_dev *dev = &loop_devs__[minor];
    dev_lock__acq(&dev->lock_);
    if (!dev->is_active_ || !dev->backing_node_ || !dev->backing_node_->read_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_nodev;
    }
    if (off >= dev->sz_)
    {
        dev_lock__rel(&dev->lock_);
        return 0;
    }
    if ((u64)sz > dev->sz_ - off)
        sz = (u32)(dev->sz_ - off);
    int nread = dev->backing_node_->read_(dev->backing_node_, off, sz, buf);
    dev_lock__rel(&dev->lock_);
    return nread;
}
int loop__write(int minor, u64 off, const u8 *buf, u32 sz)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES || !buf || sz == 0)
        return -err_inval;
    struct loop_dev *dev = &loop_devs__[minor];
    dev_lock__acq(&dev->lock_);
    if (!dev->is_active_ || dev->is_ro_ || !dev->backing_node_ || !dev->backing_node_->write_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_perm;
    }
    if (off >= dev->sz_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_nospc;
    }
    if ((u64)sz > dev->sz_ - off)
        sz = (u32)(dev->sz_ - off);
    int nwritten = dev->backing_node_->write_(dev->backing_node_, off, sz, buf);
    dev_lock__rel(&dev->lock_);
    return nwritten;
}
int loop__fetch_sz(int minor, u64 *out_sz)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES || !out_sz)
        return -err_inval;
    struct loop_dev *dev = &loop_devs__[minor];
    dev_lock__acq(&dev->lock_);
    if (!dev->is_active_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_nodev;
    }
    if (dev->is_attaching_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_busy;
    }
    *out_sz = dev->sz_;
    dev_lock__rel(&dev->lock_);
    return 0;
}
int loop__fetch_blk_drive(int minor)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES)
        return -1;
    struct loop_dev *dev = &loop_devs__[minor];
    dev_lock__acq(&dev->lock_);
    int drv = dev->is_active_ ? dev->blk_drive_ : -1;
    dev_lock__rel(&dev->lock_);
    return drv;
}
int loop__fetch_info(int minor, struct loop_info_data *out_info)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES || !out_info)
        return -err_inval;
    memset(out_info, 0, sizeof(*out_info));
    out_info->minor_ = (u32)minor;
    struct loop_dev *dev = &loop_devs__[minor];
    dev_lock__acq(&dev->lock_);
    if (dev->is_active_)
    {
        out_info->is_active_ = 1U;
        out_info->is_ro_ = dev->is_ro_ ? 1U : 0U;
        out_info->size_ = dev->sz_;
        strncpy(out_info->backing_, dev->backing_file_, sizeof(out_info->backing_) - 1);
    }
    dev_lock__rel(&dev->lock_);
    return 0;
}
bool is_loop_active(int minor)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES)
        return false;
    return loop_devs__[minor].is_active_;
}
void loop__cleanup_task(int pid)
{
    for (int i = 0; i < MAX_LOOP_DEVICES; i++)
        dev_lock__force_unlock(&loop_devs__[i].lock_, pid);
}

// end