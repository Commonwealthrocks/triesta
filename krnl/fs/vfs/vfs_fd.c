// vfs_fd.c
// last updated: 19/11/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "drivers/terminal.h"
#include "mm/heap.h"
#include "core/lock.h"
static struct vfs_node *fd_table__[MAX_FD];
static u8 fd_flags_table__[MAX_FD];
static smp_spinlock_t fd_lock__ = SMP_SPINLOCK_INIT;
struct vfs_node **vfs__fetch_cur_fds(void)
{
    if (cur_task)
        return task__fds(cur_task);
    return fd_table__;
}
u8 *vfs__fetch_cur_fd_flags(void)
{
    if (cur_task)
        return task__fd_flags(cur_task);
    return fd_flags_table__;
}
void vfs__init(void)
{
    for (int i = 0; i < MAX_FD; i++)
    {
        fd_table__[i] = 0;
        fd_flags_table__[i] = 0;
    }
    vfs__reset_mounts();
}
struct vfs_node *vfs__open_node_detached(const char *path, int flags)
{
    if (!path)
        return 0;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    if (!is_vfs_path_valid(safe_path))
        return 0;
    if (vfs__check_dac_read(safe_path) != 0)
        return 0;
    if (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND))
    {
        if (vfs__check_dac_write(safe_path) != 0)
            return 0;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m || !m->ops_ || !m->ops_->open_node_)
        return 0;
    struct vfs_node *node = 0;
    if (m->ops_->open_node_(m, rel_path, flags, &node) < 0 || !node)
        return 0;
    node->refcount_ = 1;
    node->flags_ = (u32)flags;
    return node;
}
void vfs__rel_node(struct vfs_node *node)
{
    if (!node)
        return;
    if (__sync_sub_and_fetch(&node->refcount_, 1) <= 0)
    {
        if (node->close_)
        {
            vfs_close_fn cl = node->close_;
            node->close_ = 0;
            cl(node);
        }
        mfree_kern(node);
    }
}
struct vfs_node *vfs__get_fd(int fd)
{
    if (fd < 0 || fd >= MAX_FD)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&fd_lock__, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    struct vfs_node *node = fds[fd];
    if (node)
        __sync_add_and_fetch(&node->refcount_, 1);
    spin_unlock_irqrestore(&fd_lock__, flags);
    return node;
}
int vfs__install_fd(struct vfs_node *node, u8 fd_flags_val)
{
    if (!node)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&fd_lock__, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    for (int i = 3; i < MAX_FD; i++)
    {
        if (fds[i] == 0)
        {
            if (node->refcount_ == 0)
                node->refcount_ = 1;
            fds[i] = node;
            fd_flags[i] = fd_flags_val;
            spin_unlock_irqrestore(&fd_lock__, flags);
            return i;
        }
    }
    spin_unlock_irqrestore(&fd_lock__, flags);
    return -err_mfile;
}
int vfs__alloc_fd(struct vfs_node *node)
{
    return vfs__install_fd(node, 0);
}
void vfs__close(int fd)
{
    if (fd < 0 || fd >= MAX_FD)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&fd_lock__, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    struct vfs_node *node = fds[fd];
    if (!node)
    {
        spin_unlock_irqrestore(&fd_lock__, flags);
        return;
    }
    fds[fd] = 0;
    fd_flags[fd] = 0;
    spin_unlock_irqrestore(&fd_lock__, flags);
    vfs__rel_node(node);
}
int vfs__dup2(int oldfd, int newfd)
{
    if (newfd < 0 || newfd >= MAX_FD)
        return -err_badf;
    if (newfd == oldfd)
    {
        struct vfs_node *chk = vfs__get_fd(oldfd);
        if (!chk)
            return -err_badf;
        vfs__rel_node(chk);
        return newfd;
    }
    irq_flags_t flags;
    spin_lock_irqsave(&fd_lock__, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    struct vfs_node *old_node = 0;
    if (oldfd != -1)
    {
        if (oldfd < 0 || oldfd >= MAX_FD || !fds[oldfd])
        {
            spin_unlock_irqrestore(&fd_lock__, flags);
            return -err_badf;
        }
        old_node = fds[oldfd];
        __sync_add_and_fetch(&old_node->refcount_, 1);
    }
    struct vfs_node *replaced = fds[newfd];
    fds[newfd] = old_node;
    fd_flags[newfd] = 0;
    spin_unlock_irqrestore(&fd_lock__, flags);
    if (replaced)
        vfs__rel_node(replaced);
    return newfd;
}
int vfs__dup_min(int oldfd, int minfd, int cloexec)
{
    if (minfd < 0 || minfd >= MAX_FD)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&fd_lock__, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    if (oldfd < 0 || oldfd >= MAX_FD || !fds[oldfd])
    {
        spin_unlock_irqrestore(&fd_lock__, flags);
        return -err_badf;
    }
    for (int i = minfd; i < MAX_FD; i++)
    {
        if (fds[i] == 0)
        {
            __sync_add_and_fetch(&fds[oldfd]->refcount_, 1);
            fds[i] = fds[oldfd];
            fd_flags[i] = cloexec ? FD_CLOEXEC : 0;
            spin_unlock_irqrestore(&fd_lock__, flags);
            return i;
        }
    }
    spin_unlock_irqrestore(&fd_lock__, flags);
    return -err_mfile;
}
int vfs__fcntl(int fd, int cmd, i64 arg)
{
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    if (fd < 0 || fd >= MAX_FD)
        return -err_badf;
    if (!fds[fd])
    {
        if (fd >= 0 && fd <= 2)
        {
            switch (cmd)
            {
            case F_GETFD:
                return (int)(fd_flags[fd] & FD_CLOEXEC);
            case F_SETFD:
                if (arg & FD_CLOEXEC)
                    fd_flags[fd] |= FD_CLOEXEC;
                else
                    fd_flags[fd] &= (u8)~FD_CLOEXEC;
                return 0;
            case F_GETFL:
                return (fd == 0) ? O_RDONLY : O_WRONLY;
            case F_SETFL:
                return 0;
            default:
                return -err_inval;
            }
        }
        return -err_badf;
    }
    struct vfs_node *node = fds[fd];
    switch (cmd)
    {
    case F_DUPFD:
        return vfs__dup_min(fd, (int)arg, 0);
    case F_DUPFD_CLOEXEC:
        return vfs__dup_min(fd, (int)arg, 1);
    case F_GETFD:
        return (int)(fd_flags[fd] & FD_CLOEXEC);
    case F_SETFD:
        if (arg & FD_CLOEXEC)
            fd_flags[fd] |= FD_CLOEXEC;
        else
            fd_flags[fd] &= (u8)~FD_CLOEXEC;
        return 0;
    case F_GETFL:
        return (int)node->flags_;
    case F_SETFL:
        node->flags_ = (node->flags_ & ~(u32)(O_APPEND | O_NONBLOCK)) | ((u32)arg & (O_APPEND | O_NONBLOCK));
        return 0;
    default:
        return -err_inval;
    }
}
bool is_vfs_redirected(int fd)
{
    struct vfs_node **fds = vfs__fetch_cur_fds();
    if (fd >= 0 && fd < MAX_FD)
        return fds[fd] != 0;
    return false;
}
int vfs__ioctl(int fd, u64 req, void *arg)
{
    if (fd < 0 || fd >= MAX_FD)
        return -err_badf;
    struct vfs_node **fds = vfs__fetch_cur_fds();
    if ((fd == 0 || fd == 1 || fd == 2) && (!fds || !fds[fd]))
    {
        if (req == 0x5413 && arg)
            return console__fetch_winsize((struct winsize *)arg);
        if (req == 0x5414 && arg)
            return console__set_winsize((const struct winsize *)arg);
        if (req == 0x5401 && arg)
            return console__tcgets((struct termios *)arg);
        if ((req == 0x5402 || req == 0x5403 || req == 0x5404) && arg)
            return console__tcsets((const struct termios *)arg);
        return -err_notty;
    }
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    int ioctl_res = -err_notty;
    if (node->ioctl_)
        ioctl_res = node->ioctl_(node, req, arg);
    else if (req == 0x5421 && arg)
    {
        int on = *(const int *)arg;
        if (on)
            node->flags_ |= O_NONBLOCK;
        else
            node->flags_ &= (u32)~O_NONBLOCK;
        ioctl_res = 0;
    }
    vfs__rel_node(node);
    return ioctl_res;
}

// end