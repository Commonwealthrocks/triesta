// ipcfs.c
// last updated: 23/12/2026
#include "fs/ipcfs.h"
#include "posix/errno.h"
#include "core/lock.h"
#include "core/task.h"
#include "dlib/string.h"
#include "mm/heap.h"
#define MAX_IPC_CHANNELS 64
#define IPC_BUFFER_SIZE 4096
struct ipc_chan
{
    char name_[64];
    char *buf_;
    u32 head_;
    u32 tail_;
    u32 cnt_;
    u32 owner_uid_;
    u32 owner_gid_;
    u32 mode_;
    u32 ino_;
    int open_refs_;
    bool is_used_;
};
static struct ipc_chan channels__[MAX_IPC_CHANNELS];
static bool is_ipc_init__ = false;
static smp_spinlock_t ipc_lock__ = SMP_SPINLOCK_INIT;
void ipcfs__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ipc_lock__, &flags);
    if (is_ipc_init__)
    {
        spin_unlock_irqrestore(&ipc_lock__, flags);
        return;
    }
    for (int i = 0; i < MAX_IPC_CHANNELS; i++)
    {
        channels__[i].is_used_ = false;
        channels__[i].head_ = 0;
        channels__[i].tail_ = 0;
        channels__[i].cnt_ = 0;
        channels__[i].owner_uid_ = 0;
        channels__[i].owner_gid_ = 0;
        channels__[i].mode_ = 0100600U;
        channels__[i].ino_ = (u32)(100 + i);
        channels__[i].open_refs_ = 0;
        channels__[i].name_[0] = '\0';
        channels__[i].buf_ = (char *)malloc_kern(IPC_BUFFER_SIZE);
        if (channels__[i].buf_)
            memset(channels__[i].buf_, 0, IPC_BUFFER_SIZE);
    }
    const char *defs[] = {"desktop", "notify", "audio", "clipboard"};
    for (int i = 0; i < 4; i++)
    {
        channels__[i].is_used_ = true;
        channels__[i].mode_ = 0100666U;
        strncpy(channels__[i].name_, defs[i], 63);
        channels__[i].name_[63] = '\0';
    }
    is_ipc_init__ = true;
    spin_unlock_irqrestore(&ipc_lock__, flags);
}
static int ipcfs__read(struct vfs_node *node, u64 off, u32 sz, u8 *out_buf)
{
    (void)off;
    if (!node || !node->ptr_ || !out_buf || sz == 0)
        return 0;
    struct ipc_chan *ch = (struct ipc_chan *)node->ptr_;
    if (!ch->buf_)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&ipc_lock__, &flags);
    if (!ch->is_used_ || ch->cnt_ == 0)
    {
        spin_unlock_irqrestore(&ipc_lock__, flags);
        return 0;
    }
    u32 to_read = sz;
    if (to_read > ch->cnt_)
        to_read = ch->cnt_;
    u32 first = IPC_BUFFER_SIZE - ch->tail_;
    if (first > to_read)
        first = to_read;
    memcpy(out_buf, ch->buf_ + ch->tail_, (usize)first);
    u32 second = to_read - first;
    if (second > 0)
        memcpy(out_buf + first, ch->buf_, (usize)second);
    ch->tail_ = (ch->tail_ + to_read) & (IPC_BUFFER_SIZE - 1U);
    ch->cnt_ -= to_read;
    spin_unlock_irqrestore(&ipc_lock__, flags);
    if (to_read > 0)
        poll__notify();
    return (int)to_read;
}
static int ipcfs__write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct ipc_chan *ch = (struct ipc_chan *)node->ptr_;
    if (!ch->buf_)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&ipc_lock__, &flags);
    if (!ch->is_used_)
    {
        spin_unlock_irqrestore(&ipc_lock__, flags);
        return -err_pipe;
    }
    u32 space_left = IPC_BUFFER_SIZE - ch->cnt_;
    if (space_left == 0)
    {
        spin_unlock_irqrestore(&ipc_lock__, flags);
        return 0;
    }
    u32 to_write = sz;
    if (to_write > space_left)
        to_write = space_left;
    u32 first = IPC_BUFFER_SIZE - ch->head_;
    if (first > to_write)
        first = to_write;
    memcpy(ch->buf_ + ch->head_, buf, (usize)first);
    u32 second = to_write - first;
    if (second > 0)
        memcpy(ch->buf_, buf + first, (usize)second);
    ch->head_ = (ch->head_ + to_write) & (IPC_BUFFER_SIZE - 1U);
    ch->cnt_ += to_write;
    spin_unlock_irqrestore(&ipc_lock__, flags);
    if (to_write > 0)
        poll__notify();
    return (int)to_write;
}
static void ipcfs__close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct ipc_chan *ch = (struct ipc_chan *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&ipc_lock__, &flags);
    if (ch->open_refs_ > 0)
        ch->open_refs_--;
    spin_unlock_irqrestore(&ipc_lock__, flags);
}
bool has_ipc_data(struct vfs_node *node)
{
    if (!node || node->read_ != ipcfs__read || !node->ptr_)
        return false;
    struct ipc_chan *ch = (struct ipc_chan *)node->ptr_;
    if (!ch->is_used_)
        return true;
    return (ch->cnt_ > 0);
}
bool can_ipc_write(struct vfs_node *node)
{
    if (!node || node->write_ != ipcfs__write || !node->ptr_)
        return false;
    struct ipc_chan *ch = (struct ipc_chan *)node->ptr_;
    return (ch->cnt_ < IPC_BUFFER_SIZE);
}
static int ipcfs__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    (void)mount;
    ipcfs__init();
    return 0;
}
static int ipcfs__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    (void)mount;
    if (!path || !out_node)
        return -err_inval;
    ipcfs__init();
    while (*path == '/')
        path++;
    if (*path == '\0')
        return -err_isdir;
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return -err_nomem;
    irq_flags_t flags_irq;
    spin_lock_irqsave(&ipc_lock__, &flags_irq);
    struct ipc_chan *target = 0;
    for (int i = 0; i < MAX_IPC_CHANNELS; i++)
    {
        if (channels__[i].is_used_ && strcmp(channels__[i].name_, path) == 0)
        {
            target = &channels__[i];
            break;
        }
    }
    if (!target && (flags & O_CREAT))
    {
        for (int i = 0; i < MAX_IPC_CHANNELS; i++)
        {
            if (!channels__[i].is_used_ && channels__[i].open_refs_ == 0)
            {
                channels__[i].is_used_ = true;
                strncpy(channels__[i].name_, path, 63);
                channels__[i].name_[63] = '\0';
                channels__[i].head_ = 0;
                channels__[i].tail_ = 0;
                channels__[i].cnt_ = 0;
                channels__[i].owner_uid_ = cur_task ? (u32)cur_task->euid_ : 0U;
                channels__[i].owner_gid_ = cur_task ? (u32)cur_task->egid_ : 0U;
                u32 cm = (flags & 0x20000000) ? (((u32)flags >> 20) & 0777U) : 0600U;
                channels__[i].mode_ = 0100000U | (cm & 0777U);
                target = &channels__[i];
                break;
            }
        }
    }
    if (!target)
    {
        spin_unlock_irqrestore(&ipc_lock__, flags_irq);
        mfree_kern(node);
        return (flags & O_CREAT) ? -err_nospc : -err_noent;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && target->owner_uid_ != (u32)cur_task->euid_)
    {
        u32 acc = (u32)flags & 3U;
        u32 perm = target->mode_ & 07U;
        bool is_ok = true;
        if ((acc == O_RDONLY || acc == O_RDWR) && !(perm & 4U))
            is_ok = false;
        if ((acc == O_WRONLY || acc == O_RDWR) && !(perm & 2U))
            is_ok = false;
        if (!is_ok)
        {
            spin_unlock_irqrestore(&ipc_lock__, flags_irq);
            mfree_kern(node);
            return -err_acces;
        }
    }
    target->open_refs_++;
    u32 cnt = target->cnt_;
    u32 cmode = target->mode_;
    u32 cuid = target->owner_uid_;
    u32 cgid = target->owner_gid_;
    u32 cino = target->ino_;
    char cname[64];
    strncpy(cname, target->name_, 63);
    cname[63] = '\0';
    spin_unlock_irqrestore(&ipc_lock__, flags_irq);
    memset(node, 0, sizeof(struct vfs_node));
    strncpy(node->name_, cname, 255);
    node->name_[255] = '\0';
    node->size_ = cnt;
    node->mode_ = cmode;
    node->uid_ = cuid;
    node->gid_ = cgid;
    node->inode_ = cino;
    node->read_ = ipcfs__read;
    node->write_ = ipcfs__write;
    node->close_ = ipcfs__close;
    node->ptr_ = (void *)target;
    *out_node = node;
    return 0;
}
static int ipcfs__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    (void)mount;
    if (!entries || max_entries <= 0)
        return -err_inval;
    ipcfs__init();
    while (*path == '/')
        path++;
    if (*path != '\0')
        return -err_notdir;
    int count = 0;
    irq_flags_t flags_irq;
    spin_lock_irqsave(&ipc_lock__, &flags_irq);
    for (int i = 0; i < MAX_IPC_CHANNELS && count < max_entries; i++)
    {
        if (channels__[i].is_used_)
        {
            strncpy(entries[count].name_, channels__[i].name_, 63);
            entries[count].name_[63] = '\0';
            entries[count].size_ = channels__[i].cnt_;
            entries[count].is_dir_ = false;
            count++;
        }
    }
    spin_unlock_irqrestore(&ipc_lock__, flags_irq);
    return count;
}
static int ipcfs__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!path || !out_st)
        return -err_inval;
    ipcfs__init();
    while (*path == '/')
        path++;
    if (*path == '\0')
    {
        out_st->is_dir_ = 1;
        out_st->mode_ = 0040755;
        out_st->size_ = 0;
        return 0;
    }
    irq_flags_t flags_irq;
    spin_lock_irqsave(&ipc_lock__, &flags_irq);
    for (int i = 0; i < MAX_IPC_CHANNELS; i++)
    {
        if (channels__[i].is_used_ && strcmp(channels__[i].name_, path) == 0)
        {
            out_st->is_dir_ = 0;
            out_st->mode_ = channels__[i].mode_;
            out_st->uid_ = channels__[i].owner_uid_;
            out_st->gid_ = channels__[i].owner_gid_;
            out_st->st_ino_ = channels__[i].ino_;
            out_st->size_ = channels__[i].cnt_;
            spin_unlock_irqrestore(&ipc_lock__, flags_irq);
            return 0;
        }
    }
    spin_unlock_irqrestore(&ipc_lock__, flags_irq);
    return -err_noent;
}
static int ipcfs__unlink(struct vfs_mount *mount, const char *path)
{
    (void)mount;
    if (!path)
        return -err_inval;
    ipcfs__init();
    while (*path == '/')
        path++;
    if (*path == '\0')
        return -err_isdir;
    irq_flags_t flags;
    spin_lock_irqsave(&ipc_lock__, &flags);
    for (int i = 0; i < MAX_IPC_CHANNELS; i++)
    {
        if (channels__[i].is_used_ && strcmp(channels__[i].name_, path) == 0)
        {
            if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && channels__[i].owner_uid_ != (u32)cur_task->euid_)
            {
                spin_unlock_irqrestore(&ipc_lock__, flags);
                return -err_perm;
            }
            channels__[i].is_used_ = false;
            channels__[i].head_ = 0;
            channels__[i].tail_ = 0;
            channels__[i].cnt_ = 0;
            channels__[i].name_[0] = '\0';
            spin_unlock_irqrestore(&ipc_lock__, flags);
            return 0;
        }
    }
    spin_unlock_irqrestore(&ipc_lock__, flags);
    return -err_noent;
}
struct vfs_fs_ops ipc_fs_ops__ =
    {
        .name_ = "ipcfs",
        .mount_ = ipcfs__mount,
        .open_node_ = ipcfs__open_node,
        .readdir_ = ipcfs__readdir,
        .mkdir_ = 0,
        .unlink_ = ipcfs__unlink,
        .rename_ = 0,
        .stat_ = ipcfs__stat};

// end