// loop.c
// last updated: 17/11/2026
#include "drivers/loop.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "posix/errno.h"
static struct loop_dev loop_devs__[MAX_LOOP_DEVICES];
void loop__init(void)
{
    for (int i = 0; i < MAX_LOOP_DEVICES; i++)
    {
        loop_devs__[i].is_active_ = false;
        loop_devs__[i].minor_ = i;
        loop_devs__[i].is_ro_ = false;
        loop_devs__[i].backing_file_[0] = '\0';
        loop_devs__[i].backing_node_ = 0;
        loop_devs__[i].sz_ = 0;
        dev_lock__init(&loop_devs__[i].lock_);
    }
}
int loop__attach(int minor, const char *file_path)
{
    if (minor < 0 || minor >= MAX_LOOP_DEVICES || !file_path)
        return -err_inval;
    struct loop_dev *dev = &loop_devs__[minor];
    dev_lock__acq(&dev->lock_);
    if (dev->is_active_)
    {
        dev_lock__rel(&dev->lock_);
        return -err_busy;
    }
    bool ro = false;
    struct vfs_node *node = vfs__open_node_detached(file_path, O_RDWR);
    if (!node)
    {
        node = vfs__open_node_detached(file_path, O_RDONLY);
        ro = true;
    }
    if (!node)
    {
        dev_lock__rel(&dev->lock_);
        return -err_noent;
    }
    struct stat st;
    if (vfs__stat(file_path, &st) == 0)
        dev->sz_ = st.size_;
    else
        dev->sz_ = node->size_;
    strncpy(dev->backing_file_, file_path, 255);
    dev->backing_file_[255] = '\0';
    dev->backing_node_ = node;
    dev->is_ro_ = ro;
    dev->is_active_ = true;
    dev_lock__rel(&dev->lock_);
    return 0;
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
    if (dev->backing_node_)
    {
        vfs__rel_node(dev->backing_node_);
        dev->backing_node_ = 0;
    }
    dev->backing_file_[0] = '\0';
    dev->sz_ = 0;
    dev->is_ro_ = false;
    dev->is_active_ = false;
    dev_lock__rel(&dev->lock_);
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
    int nwritten = dev->backing_node_->write_(dev->backing_node_, off, sz, buf);
    if (nwritten > 0 && off + (u32)nwritten > dev->sz_)
        dev->sz_ = off + (u32)nwritten;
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
    *out_sz = dev->sz_;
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