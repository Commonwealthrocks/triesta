// vfs_fd.c
// last updated: 27/12/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "drivers/terminal.h"
#include "exec/elf.h"
#include "fs/devfs.h"
#include "fs/epoll.h"
#include "fs/flock.h"
#include "mm/heap.h"
#include "mm/pmm.h"
#include "mm/page_cache.h"
#include "core/lock.h"
#define FD_STD_CLOSED 0x80U
static struct vfs_node *fd_table__[MAX_FD];
static u8 fd_flags_table__[MAX_FD];
static smp_spinlock_t fd_lock__ = SMP_SPINLOCK_INIT;
static inline smp_spinlock_t *fetch_fd_lock(struct task *t)
{
    return (t && t->vm_) ? &t->vm_->fd_lock__ : &fd_lock__;
}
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
char *vfs__path_alloc(void)
{
    char *p = (char *)pmm__malloc_page_raw();
    if (p)
        p[0] = '\0';
    return p;
}
void vfs__path_free(char *buf)
{
    if (buf)
        pmm__mfree_page(buf);
}
void vfs__node_set_path(struct vfs_node *node, const char *path)
{
    if (!node)
        return;
    if (node->vfs_path_)
    {
        mfree_kern(node->vfs_path_);
        node->vfs_path_ = 0;
    }
    if (!path || !path[0])
        return;
    usize len = strlen(path);
    if (len >= (usize)VFS_PATH_MAX)
        len = (usize)VFS_PATH_MAX - 1;
    char *copy = (char *)malloc_kern(len + 1);
    if (!copy)
        return;
    memcpy(copy, path, len);
    copy[len] = '\0';
    node->vfs_path_ = copy;
}
struct vfs_node *vfs__open_node_abs(const char *safe_path, int flags)
{
    if (!safe_path || safe_path[0] != '/')
        return 0;
    if ((flags & 3) == 3)
        return 0;
    if (!is_vfs_path_valid(safe_path))
        return 0;
    if (vfs__check_dac_read(safe_path) != 0)
        return 0;
    bool is_write_open = (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND)) != 0;
    if (is_write_open && vfs__check_dac_write(safe_path) != 0)
        return 0;
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
        return 0;
    if (!m->ops_ || !m->ops_->open_node_ || (is_write_open && (m->flags_ & MNT_RDONLY)))
    {
        vfs__mount_dec_ref(m);
        return 0;
    }
    struct vfs_node *node = 0;
    if (m->ops_->open_node_(m, rel_path, flags, &node) < 0 || !node)
    {
        vfs__mount_dec_ref(m);
        return 0;
    }
    node->mount_ = m;
    node->refcount_ = 1;
    node->flags_ = (u32)(flags & (3 | O_APPEND | O_NONBLOCK));
    vfs__node_set_path(node, safe_path);
    node->dev_ = m->mount_id_ ? m->mount_id_ : 1U;
    if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND))
    {
        elf__exec_cache_inval_path(safe_path);
        elf__dyn_cache_inval_path(safe_path);
        if (node->inode_)
        {
            elf__exec_cache_inval_ino(node->dev_, node->inode_);
            elf__dyn_cache_inval_ino(node->dev_, node->inode_);
            posix__hash_cache_inval_ino(node->dev_, node->inode_);
        }
    }
    if ((flags & O_TRUNC) && node->inode_)
        page_cache__truncate(node->dev_, node->inode_, 0);
    return node;
}
struct vfs_node *vfs__open_node_detached(const char *path, int flags)
{
    if (!path)
        return 0;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return 0;
    bool follow_last = !(flags & O_NOFOLLOW) && ((flags & (O_CREAT | O_EXCL)) != (O_CREAT | O_EXCL));
    if (vfs__resolve_canon(path, follow_last, safe_path, VFS_PATH_MAX) < 0)
    {
        vfs__path_free(safe_path);
        return 0;
    }
    struct vfs_node *node = vfs__open_node_abs(safe_path, flags);
    vfs__path_free(safe_path);
    return node;
}
int vfs__snapshot_task_fds(struct task *t, int *out_fds, char (*out_names)[64], u64 *out_pos, u64 *out_sz, int cap)
{
    if (!t || !out_fds || !out_names || !out_pos || !out_sz || cap <= 0)
        return 0;
    int cnt = 0;
    smp_spinlock_t *fl = fetch_fd_lock(t);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    struct vfs_node **tfds = task__fds(t);
    for (int i = 0; tfds && i < MAX_FD && cnt < cap; i++)
    {
        if (tfds[i])
        {
            out_fds[cnt] = i;
            strncpy(out_names[cnt], tfds[i]->name_[0] ? tfds[i]->name_ : "<anon>", 63);
            out_names[cnt][63] = '\0';
            out_pos[cnt] = tfds[i]->position_;
            out_sz[cnt] = tfds[i]->size_;
            cnt++;
        }
    }
    spin_unlock_irqrestore(fl, flags);
    return cnt;
}
void vfs__rel_node(struct vfs_node *node)
{
    if (!node)
        return;
    if (__sync_sub_and_fetch(&node->refcount_, 1) <= 0)
    {
        epoll__on_node_release(node);
        flock__on_node_release(node);
        struct vfs_mount *mnt = node->mount_;
        node->mount_ = 0;
        if (node->close_)
        {
            vfs_close_fn cl = node->close_;
            node->close_ = 0;
            cl(node);
        }
        if (mnt)
            vfs__mount_dec_ref(mnt);
        if (node->vfs_path_)
        {
            mfree_kern(node->vfs_path_);
            node->vfs_path_ = 0;
        }
        mfree_kern(node);
    }
}
struct vfs_node *vfs__get_fd(int fd)
{
    if (fd < 0 || fd >= MAX_FD)
        return 0;
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    struct vfs_node *node = fds[fd];
    if (node)
        __sync_add_and_fetch(&node->refcount_, 1);
    spin_unlock_irqrestore(fl, flags);
    return node;
}
int vfs__install_fd(struct vfs_node *node, u8 fd_flags_val)
{
    if (!node)
        return -err_inval;
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    for (int i = 0; i < MAX_FD; i++)
    {
        if (fds[i] == 0 && (i >= 3 || (fd_flags[i] & FD_STD_CLOSED)))
        {
            if (node->refcount_ == 0)
                node->refcount_ = 1;
            fds[i] = node;
            fd_flags[i] = (u8)(fd_flags_val & ~FD_STD_CLOSED);
            spin_unlock_irqrestore(fl, flags);
            return i;
        }
    }
    spin_unlock_irqrestore(fl, flags);
    return -err_mfile;
}
int vfs__alloc_fd(struct vfs_node *node)
{
    return vfs__install_fd(node, 0);
}
void vfs__clone_fds(struct vfs_node **dst_fds, u8 *dst_flags, struct vfs_node *const *src_fds, const u8 *src_flags)
{
    if (!dst_fds || !src_fds)
        return;
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    for (int i = 0; i < MAX_FD; i++)
    {
        dst_fds[i] = src_fds[i];
        if (dst_flags)
            dst_flags[i] = src_flags ? src_flags[i] : 0;
        if (dst_fds[i])
            __sync_add_and_fetch(&dst_fds[i]->refcount_, 1);
    }
    spin_unlock_irqrestore(fl, flags);
}
void vfs__clone_fds_cloexec(struct vfs_node **dst_fds, u8 *dst_flags, struct vfs_node *const *src_fds, const u8 *src_flags)
{
    if (!dst_fds || !src_fds)
        return;
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    for (int i = 0; i < MAX_FD; i++)
    {
        u8 fflags = src_flags ? src_flags[i] : 0;
        if (src_fds[i] && !(fflags & FD_CLOEXEC))
        {
            dst_fds[i] = src_fds[i];
            if (dst_flags)
                dst_flags[i] = fflags;
            __sync_add_and_fetch(&dst_fds[i]->refcount_, 1);
        }
        else
        {
            dst_fds[i] = 0;
            if (dst_flags)
            {
                if (i <= 2 && ((fflags & FD_STD_CLOSED) || (fflags & FD_CLOEXEC)))
                    dst_flags[i] = (u8)FD_STD_CLOSED;
                else
                    dst_flags[i] = 0;
            }
        }
    }
    spin_unlock_irqrestore(fl, flags);
}
void vfs__close_cloexec_cur(void)
{
    int owner_pid = cur_task ? (cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_) : 0;
    struct vfs_node *batch[64];
    for (;;)
    {
        int rel_cnt = 0;
        smp_spinlock_t *fl = fetch_fd_lock(cur_task);
        irq_flags_t flags;
        spin_lock_irqsave(fl, &flags);
        struct vfs_node **fds = vfs__fetch_cur_fds();
        u8 *fd_flags = vfs__fetch_cur_fd_flags();
        for (int i = 0; fds && i < MAX_FD; i++)
        {
            if (!fd_flags || !(fd_flags[i] & FD_CLOEXEC))
                continue;
            if (fds[i])
            {
                if (rel_cnt >= 64)
                    break;
                batch[rel_cnt++] = fds[i];
                fds[i] = 0;
                fd_flags[i] = (i <= 2) ? (u8)FD_STD_CLOSED : 0;
            }
            else if (i <= 2 && !(fd_flags[i] & FD_STD_CLOSED))
            {
                fd_flags[i] = (u8)FD_STD_CLOSED;
            }
        }
        spin_unlock_irqrestore(fl, flags);
        if (rel_cnt == 0)
            break;
        for (int i = 0; i < rel_cnt; i++)
        {
            if (owner_pid)
                flock__on_fd_close(batch[i], owner_pid);
            vfs__rel_node(batch[i]);
        }
    }
}
int vfs__close(int fd)
{
    if (fd < 0 || fd >= MAX_FD)
        return -err_badf;
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    struct vfs_node *node = fds[fd];
    if (!node)
    {
        if (fd <= 2 && fd_flags && !(fd_flags[fd] & FD_STD_CLOSED))
        {
            fd_flags[fd] = FD_STD_CLOSED;
            spin_unlock_irqrestore(fl, flags);
            return 0;
        }
        spin_unlock_irqrestore(fl, flags);
        return -err_badf;
    }
    fds[fd] = 0;
    fd_flags[fd] = (fd <= 2) ? (u8)FD_STD_CLOSED : 0;
    spin_unlock_irqrestore(fl, flags);
    if (cur_task)
        flock__on_fd_close(node, cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_);
    vfs__rel_node(node);
    return 0;
}
static int dup_fd_core(int oldfd, int newfd, int dup_flags, bool is_dup3)
{
    if (oldfd < 0 || oldfd >= MAX_FD || newfd < 0 || newfd >= MAX_FD)
        return -err_badf;
    if (is_dup3)
    {
        if (oldfd == newfd)
            return -err_inval;
        if ((dup_flags & ~O_CLOEXEC) != 0)
            return -err_inval;
    }
    u8 new_fd_flags = (is_dup3 && (dup_flags & O_CLOEXEC)) ? (u8)FD_CLOEXEC : 0;
    struct vfs_node *con_fallback = 0;
    if (oldfd <= 2 && oldfd != newfd)
        con_fallback = dev__mk_console_node(oldfd);
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    if (!fds || !fd_flags)
    {
        spin_unlock_irqrestore(fl, flags);
        if (con_fallback)
            vfs__rel_node(con_fallback);
        return -err_badf;
    }
    bool is_std_open = (oldfd <= 2 && !fds[oldfd] && !(fd_flags[oldfd] & FD_STD_CLOSED));
    if (oldfd == newfd)
    {
        bool is_valid = (fds[oldfd] != 0) || is_std_open;
        spin_unlock_irqrestore(fl, flags);
        return is_valid ? newfd : -err_badf;
    }
    struct vfs_node *old_node = 0;
    if (fds[oldfd])
    {
        old_node = fds[oldfd];
        __sync_add_and_fetch(&old_node->refcount_, 1);
    }
    else if (is_std_open && con_fallback)
    {
        old_node = con_fallback;
        con_fallback = 0;
    }
    else
    {
        spin_unlock_irqrestore(fl, flags);
        if (con_fallback)
            vfs__rel_node(con_fallback);
        return -err_badf;
    }
    struct vfs_node *replaced = fds[newfd];
    fds[newfd] = old_node;
    fd_flags[newfd] = new_fd_flags;
    spin_unlock_irqrestore(fl, flags);
    if (con_fallback)
        vfs__rel_node(con_fallback);
    if (replaced)
    {
        if (cur_task)
            flock__on_fd_close(replaced, cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_);
        vfs__rel_node(replaced);
    }
    return newfd;
}
int vfs__dup2(int oldfd, int newfd)
{
    return dup_fd_core(oldfd, newfd, 0, false);
}
int vfs__dup3(int oldfd, int newfd, int dup_flags)
{
    return dup_fd_core(oldfd, newfd, dup_flags, true);
}
int vfs__dup_min(int oldfd, int minfd, int cloexec)
{
    if (minfd < 0 || minfd >= MAX_FD)
        return -err_inval;
    struct vfs_node *con_fallback = 0;
    if (oldfd >= 0 && oldfd <= 2 && !is_vfs_redirected(oldfd))
        con_fallback = dev__mk_console_node(oldfd);
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    bool is_std_open = (oldfd >= 0 && oldfd <= 2 && fds && !fds[oldfd] && fd_flags && !(fd_flags[oldfd] & FD_STD_CLOSED));
    if (oldfd < 0 || oldfd >= MAX_FD || !fds || !fd_flags || (!fds[oldfd] && !(is_std_open && con_fallback)))
    {
        spin_unlock_irqrestore(fl, flags);
        if (con_fallback)
            vfs__rel_node(con_fallback);
        return -err_badf;
    }
    struct vfs_node *src_node = fds[oldfd] ? fds[oldfd] : con_fallback;
    for (int i = minfd; i < MAX_FD; i++)
    {
        if (fds[i] == 0 && (i >= 3 || (fd_flags[i] & FD_STD_CLOSED)))
        {
            if (src_node != con_fallback)
                __sync_add_and_fetch(&src_node->refcount_, 1);
            else
                con_fallback = 0;
            fds[i] = src_node;
            fd_flags[i] = cloexec ? FD_CLOEXEC : 0;
            spin_unlock_irqrestore(fl, flags);
            if (con_fallback)
                vfs__rel_node(con_fallback);
            return i;
        }
    }
    spin_unlock_irqrestore(fl, flags);
    if (con_fallback)
        vfs__rel_node(con_fallback);
    return -err_mfile;
}
int vfs__fcntl(int fd, int cmd, i64 arg)
{
    if (fd < 0 || fd >= MAX_FD)
        return -err_badf;
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    struct vfs_node *node = fds ? fds[fd] : 0;
    if (!node)
    {
        if (fd >= 0 && fd <= 2 && fd_flags && !(fd_flags[fd] & FD_STD_CLOSED))
        {
            if (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC)
            {
                spin_unlock_irqrestore(fl, flags);
                return vfs__dup_min(fd, (int)arg, cmd == F_DUPFD_CLOEXEC);
            }
            int res = -err_inval;
            switch (cmd)
            {
            case F_GETFD:
                res = (int)(fd_flags[fd] & FD_CLOEXEC);
                break;
            case F_SETFD:
                if (arg & FD_CLOEXEC)
                    fd_flags[fd] |= FD_CLOEXEC;
                else
                    fd_flags[fd] &= (u8)~FD_CLOEXEC;
                res = 0;
                break;
            case F_GETFL:
                res = (fd == 0) ? O_RDONLY : O_WRONLY;
                break;
            case F_SETFL:
                res = 0;
                break;
            default:
                break;
            }
            spin_unlock_irqrestore(fl, flags);
            return res;
        }
        spin_unlock_irqrestore(fl, flags);
        return -err_badf;
    }
    __sync_add_and_fetch(&node->refcount_, 1);
    if (cmd == F_GETFD)
    {
        int r = (int)(fd_flags[fd] & FD_CLOEXEC);
        spin_unlock_irqrestore(fl, flags);
        vfs__rel_node(node);
        return r;
    }
    if (cmd == F_SETFD)
    {
        if (arg & FD_CLOEXEC)
            fd_flags[fd] |= FD_CLOEXEC;
        else
            fd_flags[fd] &= (u8)~FD_CLOEXEC;
        spin_unlock_irqrestore(fl, flags);
        vfs__rel_node(node);
        return 0;
    }
    spin_unlock_irqrestore(fl, flags);
    int res = -err_inval;
    switch (cmd)
    {
    case F_DUPFD:
        res = vfs__dup_min(fd, (int)arg, 0);
        break;
    case F_DUPFD_CLOEXEC:
        res = vfs__dup_min(fd, (int)arg, 1);
        break;
    case F_GETFL:
        res = (int)(node->flags_ & (3U | O_APPEND | O_NONBLOCK));
        break;
    case F_SETFL:
    {
        u32 mask = (u32)(O_APPEND | O_NONBLOCK);
        u32 bits = (u32)arg & mask;
        u32 cur_fl = __atomic_load_n(&node->flags_, __ATOMIC_ACQUIRE);
        while (!__atomic_compare_exchange_n(&node->flags_, &cur_fl, (cur_fl & ~mask) | bits, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
        }
        res = 0;
        break;
    }
    default:
        res = -err_inval;
        break;
    }
    vfs__rel_node(node);
    return res;
}
bool is_vfs_redirected(int fd)
{
    if (fd < 0 || fd >= MAX_FD)
        return false;
    smp_spinlock_t *fl = fetch_fd_lock(cur_task);
    irq_flags_t flags;
    spin_lock_irqsave(fl, &flags);
    struct vfs_node **fds = vfs__fetch_cur_fds();
    u8 *fd_flags = vfs__fetch_cur_fd_flags();
    bool redir = (fds && fds[fd] != 0) || (fd <= 2 && fd_flags && (fd_flags[fd] & FD_STD_CLOSED));
    spin_unlock_irqrestore(fl, flags);
    return redir;
}
int vfs__ioctl(int fd, u64 req, void *arg)
{
    if (fd < 0 || fd >= MAX_FD)
        return -err_badf;
    struct vfs_node **fds = vfs__fetch_cur_fds();
    if ((fd == 0 || fd == 1 || fd == 2) && !is_vfs_redirected(fd))
    {
        if (req == 0x5413 && arg)
            return console__fetch_winsize((struct winsize *)arg);
        if (req == 0x5414 && arg)
            return console__set_winsize((const struct winsize *)arg);
        if (req == 0x5401 && arg)
            return console__tcgets((struct termios *)arg);
        if ((req == 0x5402 || req == 0x5403 || req == 0x5404) && arg)
        {
            if (req == 0x5404)
                console__flush_input();
            return console__tcsets((const struct termios *)arg);
        }
        if (req == 0x540F && arg)
        {
            *(int *)arg = console__fetch_fg_pgrp();
            return 0;
        }
        if (req == 0x5410 && arg)
        {
            int pgid = *(const int *)arg;
            if (pgid <= 1)
                return -err_inval;
            int bg_rc = console__check_bg_tcset();
            if (bg_rc < 0)
                return bg_rc;
            if (!is_task_pgrp_settable(cur_task, pgid))
                return -err_perm;
            console__set_fg_pgrp(pgid);
            return 0;
        }
        if (req == 0x540E)
            return 0;
        if (req == 0x541B && arg)
        {
            *(int *)arg = console__avail_bytes();
            return 0;
        }
        if (req == 0x540B)
        {
            int sel = (int)(u64)arg;
            if (sel == 0 || sel == 2)
                console__flush_input();
            return 0;
        }
        if (req == 0x540A)
        {
            int act = (int)(u64)arg;
            if (act == 0)
                console__set_output_paused(true);
            else if (act == 1)
                console__set_output_paused(false);
            return 0;
        }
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
            __atomic_or_fetch(&node->flags_, (u32)O_NONBLOCK, __ATOMIC_ACQ_REL);
        else
            __atomic_and_fetch(&node->flags_, ~(u32)O_NONBLOCK, __ATOMIC_ACQ_REL);
        ioctl_res = 0;
    }
    vfs__rel_node(node);
    return ioctl_res;
}

// end