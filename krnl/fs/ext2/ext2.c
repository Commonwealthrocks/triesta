// ext2.c
// last updated: 21/12/2026
#include "ext2_internal.h"
#include "posix/errno.h"
#include "arch/smp.h"
#include "core/serial.h"
#include "fs/custody.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "mm/heap.h"
#include "security/sandbox.h"
smp_spinlock_t ext2_lock__ = SMP_SPINLOCK_INIT;
static inline smp_spinlock_t *ext2__mnt_lock(struct vfs_mount *mount)
{
    return (mount && mount->fs_data_) ? &((struct ext2_fs_info *)mount->fs_data_)->lock_ : &ext2_lock__;
}
static bool is_ext2_write_blocked(u32 i_flags, bool is_append_write)
{
    if (i_flags & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_READONLY))
        return true;
    if ((i_flags & TRIESTA_FL_APPEND) && !is_append_write)
        return true;
    return false;
}
static int ext2__node_read(struct vfs_node *node, u64 off, u32 sz, u8 *out_buf)
{
    if (!node || !node->ptr_)
        return -err_inval;
    struct ext2_file_handle *fh = (struct ext2_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext2_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    int res = ext2__inode_read_data(fh->fs_, &fh->ic_->inode_, off, sz, out_buf);
    spin_unlock_irqrestore(lk, flags);
    return res;
}
static int ext2__node_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    if (!node || !node->ptr_)
        return -err_inval;
    struct ext2_file_handle *fh = (struct ext2_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext2_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    if (is_ext2_write_blocked(fh->ic_->inode_.i_flags_, (node->flags_ & O_APPEND) != 0))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (node->flags_ & O_APPEND)
    {
        off = fh->ic_->inode_.i_size_;
        node->position_ = fh->ic_->inode_.i_size_;
    }
    int written = ext2__inode_write_data(fh->fs_, fh->ino_, &fh->ic_->inode_, off, sz, buf);
    if (written > 0)
    {
        fh->ic_->is_dirty_ = true;
        node->size_ = fh->ic_->inode_.i_size_;
    }
    spin_unlock_irqrestore(lk, flags);
    return written;
}
static int ext2__node_truncate(struct vfs_node *node, u64 new_sz_64)
{
    if (!node || !node->ptr_)
        return -err_badf;
    if (new_sz_64 > 0x7FFFFFFFULL)
        return -err_inval;
    u32 new_sz = (u32)new_sz_64;
    struct ext2_file_handle *fh = (struct ext2_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext2_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext2_incore_inode *ic = fh->ic_;
    if (!ic)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    if ((ic->inode_.i_mode_ & 0170000U) == EXT2_S_IFDIR)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_isdir;
    }
    if (is_ext2_write_blocked(ic->inode_.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (new_sz == 0)
    {
        ext2__inode_trunc(fh->fs_, fh->ino_, &ic->inode_);
    }
    else if (new_sz < ic->inode_.i_size_)
    {
        ext2__inode_trunc_to(fh->fs_, fh->ino_, &ic->inode_, new_sz);
    }
    else if (new_sz > ic->inode_.i_size_)
    {
        u8 *zeros = (u8 *)malloc_kern(4096);
        if (!zeros)
        {
            spin_unlock_irqrestore(lk, flags);
            return -err_nomem;
        }
        memset(zeros, 0, 4096);
        u32 cur = ic->inode_.i_size_;
        while (cur < new_sz)
        {
            u32 chunk = new_sz - cur;
            if (chunk > 4096U)
                chunk = 4096U;
            int w = ext2__inode_write_data(fh->fs_, fh->ino_, &ic->inode_, cur, chunk, zeros);
            if (w <= 0)
            {
                mfree_kern(zeros);
                spin_unlock_irqrestore(lk, flags);
                return -err_nospc;
            }
            cur += (u32)w;
        }
        mfree_kern(zeros);
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        ic->inode_.i_mode_ &= (u16)~06000U;
    ic->is_dirty_ = true;
    custody__update_ino(fh->fs_, fh->ino_, &ic->inode_);
    node->size_ = ic->inode_.i_size_;
    node->mode_ = ic->inode_.i_mode_;
    spin_unlock_irqrestore(lk, flags);
    return 0;
}
static int ext2__node_fchmod(struct vfs_node *node, u32 mode)
{
    if (!node || !node->ptr_)
        return -err_badf;
    struct ext2_file_handle *fh = (struct ext2_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext2_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext2_incore_inode *ic = fh->ic_;
    if (!ic)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    if (ic->inode_.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        (u32)cur_task->euid_ != (u32)ic->inode_.i_uid_)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        mode &= ~06000U;
    ic->inode_.i_mode_ = (u16)((ic->inode_.i_mode_ & ~07777U) | (mode & 07777U));
    ic->inode_.i_mtime_ = ext2__fetch_unix_time();
    ext2__write_inode(fh->fs_, fh->ino_, &ic->inode_);
    custody__update_ino(fh->fs_, fh->ino_, &ic->inode_);
    node->mode_ = ic->inode_.i_mode_;
    node->mtime_ = ic->inode_.i_mtime_;
    spin_unlock_irqrestore(lk, flags);
    return 0;
}
static int ext2__node_fchown(struct vfs_node *node, u32 uid, u32 gid)
{
    if (!node || !node->ptr_)
        return -err_badf;
    struct ext2_file_handle *fh = (struct ext2_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext2_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext2_incore_inode *ic = fh->ic_;
    if (!ic)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    if (ic->inode_.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (uid != (u32)-1)
        ic->inode_.i_uid_ = (u16)uid;
    if (gid != (u32)-1)
        ic->inode_.i_gid_ = (u16)gid;
    ic->inode_.i_mode_ &= (u16)~06000U;
    ic->inode_.i_mtime_ = ext2__fetch_unix_time();
    ext2__write_inode(fh->fs_, fh->ino_, &ic->inode_);
    custody__update_ino(fh->fs_, fh->ino_, &ic->inode_);
    node->uid_ = ic->inode_.i_uid_;
    node->gid_ = ic->inode_.i_gid_;
    node->mode_ = ic->inode_.i_mode_;
    node->mtime_ = ic->inode_.i_mtime_;
    spin_unlock_irqrestore(lk, flags);
    return 0;
}
static int ext2__node_stat(struct vfs_node *node, struct stat *out_st)
{
    if (!node || !node->ptr_ || !out_st)
        return -err_badf;
    struct ext2_file_handle *fh = (struct ext2_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext2_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext2_incore_inode *ic = fh->ic_;
    if (!ic)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    struct ext2_inode in = ic->inode_;
    u32 ino = fh->ino_;
    u32 dev = fh->fs_ ? (u32)(fh->fs_->drive_ + 1) : 1U;
    spin_unlock_irqrestore(lk, flags);
    out_st->size_ = in.i_size_;
    out_st->is_dir_ = ((in.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFDIR) ? 1 : 0;
    out_st->mode_ = in.i_mode_;
    out_st->uid_ = in.i_uid_;
    out_st->gid_ = in.i_gid_;
    out_st->mtime_ = in.i_mtime_;
    out_st->st_dev_ = dev;
    out_st->st_ino_ = ino;
    out_st->st_nlink_ = in.i_links_count_;
    return 0;
}
static void ext2__node_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct ext2_file_handle *fh = (struct ext2_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext2_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext2_incore_inode *ic = fh->ic_;
    if (ic)
    {
        bool was_dirty = ic->is_dirty_;
        if (was_dirty)
        {
            ext2__write_inode(fh->fs_, fh->ino_, &ic->inode_);
            ic->is_dirty_ = false;
            if (!ic->is_unlinked_)
                custody__update_ino(fh->fs_, fh->ino_, &ic->inode_);
        }
        if (fh->path_[0] != '\0' && !ic->is_unlinked_)
            custody__insert(fh->fs_, fh->path_, fh->ino_, &ic->inode_);
        irq_flags_t iflags;
        spin_lock_irqsave(&ext2_icache_lock__, &iflags);
        ic->refcount_--;
        bool should_drop = (ic->refcount_ <= 0);
        bool should_free = (should_drop && ic->is_unlinked_ && ic->inode_.i_links_count_ == 0);
        if (should_drop && !should_free)
            ext2__icache_drop_locked__(ic);
        spin_unlock_irqrestore(&ext2_icache_lock__, iflags);
        if (should_free)
        {
            ext2__inode_trunc(fh->fs_, fh->ino_, &ic->inode_);
            ext2__free_inode(fh->fs_, fh->ino_, (ic->inode_.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFDIR);
            was_dirty = true;
            spin_lock_irqsave(&ext2_icache_lock__, &iflags);
            ext2__icache_drop_locked__(ic);
            spin_unlock_irqrestore(&ext2_icache_lock__, iflags);
        }
        if (was_dirty)
            ext2__flush_meta_locked(fh->fs_);
    }
    mfree_kern(node->ptr_);
    node->ptr_ = 0;
    spin_unlock_irqrestore(lk, flags);
}
static int ext2__mount(int drive, struct vfs_mount *mount)
{
    u8 sb_buf[1024];
    if (bcache__read_sects(drive, 2, 2, sb_buf) != 0)
        return -err_io;
    struct ext2_superblock *sb = (struct ext2_superblock *)sb_buf;
    if (sb->s_magic_ != EXT2_MAGIC || sb->s_log_block_size_ > 2 || sb->s_blocks_per_group_ == 0 || sb->s_inodes_per_group_ == 0 || sb->s_blocks_count_ == 0)
        return -err_inval;
    if ((sb->s_feature_compat_ & 0x0004U) != 0 || (sb->s_feature_incompat_ & ~0x0002U) != 0 || (sb->s_feature_ro_compat_ & ~0x0003U) != 0)
        return -err_inval;
    u32 blk_sz = 1024U << sb->s_log_block_size_;
    if (sb->s_blocks_per_group_ > blk_sz * 8U || sb->s_inodes_per_group_ > blk_sz * 8U || sb->s_first_data_block_ >= sb->s_blocks_count_)
        return -err_inval;
    u16 inode_sz = (sb->s_rev_level_ >= 1 && sb->s_inode_size_ > 0) ? sb->s_inode_size_ : 128U;
    if (inode_sz < sizeof(struct ext2_inode) || inode_sz > blk_sz)
        return -err_inval;
    u64 ng_u64 = ((u64)sb->s_blocks_count_ + (u64)sb->s_blocks_per_group_ - 1ULL) / (u64)sb->s_blocks_per_group_;
    if (ng_u64 == 0 || ng_u64 > 65536ULL)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)malloc_kern(sizeof(struct ext2_fs_info));
    if (!fs)
        return -err_nomem;
    memset(fs, 0, sizeof(*fs));
    memcpy(&fs->sb_, sb, sizeof(struct ext2_superblock));
    fs->drive_ = drive;
    fs->blk_sz_ = blk_sz;
    fs->sects_per_blk_ = fs->blk_sz_ / 512U;
    fs->num_groups_ = (u32)ng_u64;
    fs->inode_sz_ = inode_sz;
    u32 bgd_block = (fs->blk_sz_ == 1024) ? 2 : 1;
    u64 bgd_bytes = ng_u64 * (u64)sizeof(struct ext2_bgd);
    u64 bgd_blocks_cnt = (bgd_bytes + fs->blk_sz_ - 1ULL) / fs->blk_sz_;
    if (bgd_blocks_cnt == 0 || (bgd_blocks_cnt * fs->blk_sz_) > (16ULL * 1024ULL * 1024ULL))
    {
        mfree_kern(fs);
        return -err_inval;
    }
    u8 *bgd_buf = (u8 *)malloc_kern((usize)(bgd_blocks_cnt * fs->blk_sz_));
    if (!bgd_buf)
    {
        mfree_kern(fs);
        return -err_nomem;
    }
    for (u32 b = 0; b < bgd_blocks_cnt; b++)
    {
        if (ext2__read_blk(fs, bgd_block + b, bgd_buf + (b * fs->blk_sz_)) != 0)
        {
            mfree_kern(bgd_buf);
            mfree_kern(fs);
            return -err_io;
        }
    }
    fs->bgd_ = (struct ext2_bgd *)bgd_buf;
    fs->bgd_blocks_cnt_ = (u32)bgd_blocks_cnt;
    fs->bgd_dirty_ = (u8 *)malloc_kern((usize)bgd_blocks_cnt);
    if (!fs->bgd_dirty_)
    {
        mfree_kern(bgd_buf);
        mfree_kern(fs);
        return -err_nomem;
    }
    memset(fs->bgd_dirty_, 0, (usize)bgd_blocks_cnt);
    fs->dir_scratch_ = (u8 *)malloc_kern(fs->blk_sz_);
    mount->fs_data_ = fs;
    return 0;
}
bool is_ext2_canon_cached(struct vfs_mount *mount, const char *rel_path, bool is_follow_last)
{
    if (!mount || !mount->fs_data_ || !rel_path || rel_path[0] != '/')
        return false;
    if (rel_path[1] == '\0')
        return true;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    irq_flags_t lf;
    spin_lock_irqsave(&fs->lock_, &lf);
    bool is_ok = is_ext2_custody_ancestors_ok(fs, rel_path);
    spin_unlock_irqrestore(&fs->lock_, lf);
    if (!is_ok)
        return false;
    u32 ino = 0;
    struct ext2_inode inode;
    int cres = custody__grp(fs, rel_path, &ino, &inode);
    if (cres > 0)
        return true;
    if (cres == 0)
    {
        if (!is_follow_last)
            return true;
        return (inode.i_mode_ & EXT2_S_IFMT) != EXT2_S_IFLNK;
    }
    return false;
}
// locked ->
static int ext2__open_node__(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    u32 ino = 0;
    struct ext2_inode inode;
    bool is_excl = ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL));
    bool follow_last = !(flags & O_NOFOLLOW) && !is_excl;
    bool is_unveil_needed = (cur_task && cur_task->is_ring3_ && cur_task->is_unveil_active_);
    char resolved[256];
    resolved[0] = '\0';
    int resolve_res = ext2__resolve_path_ex(fs, path, follow_last, 0, &ino, &inode, is_unveil_needed ? resolved : 0, is_unveil_needed ? (int)sizeof(resolved) : 0);
    if (resolve_res == 0 && is_excl)
        return -err_exist;
    if (resolve_res == 0 && (flags & O_NOFOLLOW) &&
        (inode.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFLNK)
        return -err_loop;
    if (resolve_res == 0 && cur_task && cur_task->is_ring3_ && cur_task->is_unveil_active_ && resolved[0] != '\0')
    {
        char full_safe[256];
        if (mount->mount_point_[0] == '/' && mount->mount_point_[1] == '\0')
        {
            strncpy(full_safe, resolved, 255);
            full_safe[255] = '\0';
        }
        else
        {
            usize ml = strlen(mount->mount_point_);
            usize rl = strlen(resolved);
            if (ml + rl >= sizeof(full_safe))
                return -err_nametoolong;
            strcpy(full_safe, mount->mount_point_);
            strcat(full_safe, resolved);
        }
        u32 ureq = UNVEIL_READ;
        if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND))
            ureq |= UNVEIL_WRITE;
        if (!is_unveil_safe_ok(cur_task, full_safe, ureq))
            return -err_acces;
    }
    if (resolve_res == -err_noent && (flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL) && follow_last)
    {
        u32 link_ino = 0;
        struct ext2_inode link_inode;
        if (ext2__resolve_path_ex(fs, path, false, 0, &link_ino, &link_inode, 0, 0) == 0)
            return -err_exist;
    }
    if (resolve_res != 0)
    {
        if (resolve_res == -err_notdir || resolve_res == -err_io || resolve_res == -err_loop || resolve_res == -err_acces)
            return resolve_res;
        if (!(flags & O_CREAT))
            return (resolve_res < 0) ? resolve_res : -err_noent;
        char parent_path[256];
        char name[256];
        ext2__split_path(path, parent_path, name);
        u32 parent_ino = 0;
        struct ext2_inode parent_inode;
        int pres = ext2__resolve_path(fs, parent_path, &parent_ino, &parent_inode);
        if (pres != 0)
            return pres;
        if ((parent_inode.i_mode_ & EXT2_S_IFMT) != EXT2_S_IFDIR)
            return -err_notdir;
        if (ext2__check_perm(&parent_inode, O_WRONLY, cur_task) != 0)
            return -err_acces;
        if (is_ext2_write_blocked(parent_inode.i_flags_, true))
            return -err_perm;
        ino = ext2__alloc_inode(fs, false);
        if (ino == 0)
            return -err_nospc;
        memset(&inode, 0, sizeof(inode));
        u32 um = (cur_task && cur_task->is_ring3_) ? (u32)(cur_task->umask_ & 0777U) : 022U;
        u32 create_mode = (flags & 0x20000000U) ? (u32)((flags >> 20) & 0777U) : (0666U & ~um);
        inode.i_mode_ = (u16)(EXT2_S_IFREG | create_mode);
        inode.i_uid_ = cur_task ? (u16)cur_task->euid_ : 0;
        inode.i_gid_ = cur_task ? (u16)cur_task->gid_ : 0;
        inode.i_links_count_ = 1;
        inode.i_size_ = 0;
        inode.i_blocks_ = 0;
        inode.i_mtime_ = ext2__fetch_unix_time();
        ext2__write_inode(fs, ino, &inode);
        if (ext2__dir_add_entry(fs, parent_ino, &parent_inode, name, ino, EXT2_FT_REG_FILE) != 0)
        {
            ext2__free_inode(fs, ino, false);
            return -err_nospc;
        }
        custody__inval_prefix(fs, path);
        custody__insert(fs, path, ino, &inode);
    }
    else
    {
        if ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL))
            return -err_exist;
        if ((inode.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFDIR && (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_CREAT)))
            return -err_isdir;
        if (ext2__check_perm(&inode, flags, cur_task) != 0)
            return -err_acces;
        if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND))
        {
            bool is_app = ((flags & O_APPEND) != 0) && !(flags & O_TRUNC);
            if (is_ext2_write_blocked(inode.i_flags_, is_app))
                return -err_perm;
        }
        if ((flags & O_TRUNC) && (inode.i_mode_ & EXT2_S_IFMT) != EXT2_S_IFDIR)
        {
            if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
                inode.i_mode_ &= (u16)~06000U;
            inode.i_mtime_ = ext2__fetch_unix_time();
            ext2__inode_trunc(fs, ino, &inode);
            struct ext2_incore_inode *live = ext2__find_incore__(fs, ino);
            if (live)
                live->inode_ = inode;
            custody__update_ino(fs, ino, &inode);
            custody__insert(fs, path, ino, &inode);
        }
    }
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return -err_nomem;
    memset(node, 0, sizeof(struct vfs_node));
    struct ext2_file_handle *fh = (struct ext2_file_handle *)malloc_kern(sizeof(struct ext2_file_handle));
    if (!fh)
    {
        mfree_kern(node);
        return -err_nomem;
    }
    struct ext2_incore_inode *ic = ext2__iget__(fs, ino, &inode);
    if (!ic)
    {
        mfree_kern(fh);
        mfree_kern(node);
        return -err_nfile;
    }
    fh->fs_ = fs;
    fh->ino_ = ino;
    fh->ic_ = ic;
    strncpy(fh->path_, path, 255);
    fh->path_[255] = '\0';
    const char *base = path;
    for (int i = 0; path[i]; i++)
    {
        if (path[i] == '/' && path[i + 1] != '\0')
            base = &path[i + 1];
    }
    strncpy(node->name_, base, 255);
    node->flags_ = (u32)flags;
    node->size_ = ic->inode_.i_size_;
    node->inode_ = ino;
    node->position_ = 0;
    node->mode_ = ic->inode_.i_mode_;
    node->uid_ = ic->inode_.i_uid_;
    node->gid_ = ic->inode_.i_gid_;
    node->mtime_ = ic->inode_.i_mtime_;
    node->dev_ = (u32)(fs->drive_ + 1);
    node->read_ = ext2__node_read;
    node->write_ = ext2__node_write;
    node->close_ = ext2__node_close;
    node->truncate_ = ext2__node_truncate;
    node->fchmod_ = ext2__node_fchmod;
    node->fchown_ = ext2__node_fchown;
    node->stat_ = ext2__node_stat;
    node->ptr_ = fh;
    *out_node = node;
    return 0;
}
static int ext2__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__open_node__(mount, path, flags, out_node);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
// locked ->
static int ext2__readdir__(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    u32 dir_ino = 0;
    struct ext2_inode dir_inode;
    int dres = ext2__resolve_path(fs, path, &dir_ino, &dir_inode);
    if (dres != 0)
        return dres;
    if ((dir_inode.i_mode_ & EXT2_S_IFMT) != EXT2_S_IFDIR)
        return -err_notdir;
    if (ext2__check_perm(&dir_inode, O_RDONLY, cur_task) != 0)
        return -err_acces;
    u32 dir_sz = dir_inode.i_size_;
    u64 off = 0;
    int count = 0;
    u8 *block_buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!block_buf)
        return -err_nomem;
    while (off < (u64)dir_sz && count < max_entries)
    {
        u32 block_idx = (u32)(off / (u64)fs->blk_sz_);
        u32 phys_blk = ext2__fetch_blk_lba(fs, &dir_inode, block_idx);
        if (phys_blk == 0)
        {
            off += fs->blk_sz_;
            continue;
        }
        if (ext2__read_blk(fs, phys_blk, block_buf) != 0)
        {
            mfree_kern(block_buf);
            return count;
        }
        u32 in_block = 0;
        while (in_block + 8U <= fs->blk_sz_ && (off + (u64)in_block) < (u64)dir_sz && count < max_entries)
        {
            struct ext2_dir_entry_2 *entry = (struct ext2_dir_entry_2 *)(block_buf + in_block);
            if (entry->rec_len_ < 8U || in_block + entry->rec_len_ > fs->blk_sz_)
                break;
            if (entry->inode_ != 0 && (u32)entry->name_len_ + 8U <= entry->rec_len_)
            {
                int nlen = entry->name_len_ < 255 ? entry->name_len_ : 255;
                memcpy(entries[count].name_, entry->name_, (usize)nlen);
                entries[count].name_[nlen] = '\0';
                entries[count].is_dir_ = (entry->file_type_ == EXT2_FT_DIR);
                struct ext2_inode file_ino;
                if (ext2__read_inode(fs, entry->inode_, &file_ino) == 0)
                    entries[count].size_ = file_ino.i_size_;
                else
                    entries[count].size_ = 0;
                count++;
            }
            in_block += entry->rec_len_;
        }
        off += fs->blk_sz_;
    }
    mfree_kern(block_buf);
    return count;
}
// locked ->
static int ext2__mkdir__(struct vfs_mount *mount, const char *path, u32 mode)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    char parent_path[256];
    char name[256];
    ext2__split_path(path, parent_path, name);
    u32 parent_ino = 0;
    struct ext2_inode parent_inode;
    int pres = ext2__resolve_path(fs, parent_path, &parent_ino, &parent_inode);
    if (pres != 0)
        return pres;
    if ((parent_inode.i_mode_ & EXT2_S_IFMT) != EXT2_S_IFDIR)
        return -err_notdir;
    if (ext2__check_perm(&parent_inode, O_WRONLY, cur_task) != 0)
        return -err_acces;
    if (is_ext2_write_blocked(parent_inode.i_flags_, true))
        return -err_perm;
    u32 dummy_ino = 0;
    u8 dummy_type = 0;
    if (ext2__grp_dir(fs, &parent_inode, name, &dummy_ino, &dummy_type) == 0)
        return -err_exist;
    u32 new_ino = ext2__alloc_inode(fs, true);
    if (new_ino == 0)
        return -err_nospc;
    u32 dir_block = ext2__alloc_blk(fs);
    if (dir_block == 0)
    {
        ext2__free_inode(fs, new_ino, true);
        return -err_nospc;
    }
    u8 *block_buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!block_buf)
    {
        ext2__free_blk(fs, dir_block);
        ext2__free_inode(fs, new_ino, true);
        return -err_nomem;
    }
    memset(block_buf, 0, fs->blk_sz_);
    struct ext2_dir_entry_2 *dot = (struct ext2_dir_entry_2 *)block_buf;
    dot->inode_ = new_ino;
    dot->rec_len_ = 12;
    dot->name_len_ = 1;
    dot->file_type_ = EXT2_FT_DIR;
    dot->name_[0] = '.';
    struct ext2_dir_entry_2 *dotdot = (struct ext2_dir_entry_2 *)(block_buf + 12);
    dotdot->inode_ = parent_ino;
    dotdot->rec_len_ = (u16)(fs->blk_sz_ - 12);
    dotdot->name_len_ = 2;
    dotdot->file_type_ = EXT2_FT_DIR;
    dotdot->name_[0] = '.';
    dotdot->name_[1] = '.';
    ext2__write_blk(fs, dir_block, block_buf);
    mfree_kern(block_buf);
    struct ext2_inode new_inode;
    memset(&new_inode, 0, sizeof(new_inode));
    u32 um = (cur_task && cur_task->is_ring3_) ? (u32)(cur_task->umask_ & 0777U) : 022U;
    u32 dir_mode = ((mode & 0777U) & ~um) & 0777U;
    new_inode.i_mode_ = (u16)(EXT2_S_IFDIR | dir_mode);
    new_inode.i_uid_ = cur_task ? (u16)cur_task->euid_ : 0;
    new_inode.i_gid_ = cur_task ? (u16)cur_task->gid_ : 0;
    new_inode.i_size_ = fs->blk_sz_;
    new_inode.i_blocks_ = fs->blk_sz_ / 512U;
    new_inode.i_links_count_ = 2;
    new_inode.i_block_[0] = dir_block;
    new_inode.i_mtime_ = ext2__fetch_unix_time();
    ext2__write_inode(fs, new_ino, &new_inode);
    if (ext2__dir_add_entry(fs, parent_ino, &parent_inode, name, new_ino, EXT2_FT_DIR) != 0)
    {
        ext2__free_blk(fs, dir_block);
        ext2__free_inode(fs, new_ino, true);
        return -err_nospc;
    }
    parent_inode.i_links_count_++;
    ext2__write_inode(fs, parent_ino, &parent_inode);
    ext2__flush_meta_locked(fs);
    custody__update_ino(fs, parent_ino, &parent_inode);
    custody__inval_prefix(fs, path);
    custody__insert(fs, path, new_ino, &new_inode);
    return 0;
}
static int ext2__mkdir_mode(struct vfs_mount *mount, const char *path, u32 mode)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__mkdir__(mount, path, mode);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
static int ext2__mkdir(struct vfs_mount *mount, const char *path)
{
    return ext2__mkdir_mode(mount, path, 0777U);
}
// locked ->
static int ext2__unlink__(struct vfs_mount *mount, const char *path)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    char parent_path[256];
    char name[256];
    ext2__split_path(path, parent_path, name);
    u32 parent_ino = 0;
    struct ext2_inode parent_inode;
    int pres = ext2__resolve_path(fs, parent_path, &parent_ino, &parent_inode);
    if (pres != 0)
        return pres;
    if (ext2__check_perm(&parent_inode, O_WRONLY, cur_task) != 0)
        return -err_acces;
    u32 target_ino = 0;
    u8 target_type = 0;
    if (ext2__grp_dir(fs, &parent_inode, name, &target_ino, &target_type) != 0)
        return -err_noent;
    struct ext2_inode target_inode;
    if (ext2__read_inode(fs, target_ino, &target_inode) != 0)
        return -err_io;
    if (parent_inode.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
        return -err_perm;
    if (target_inode.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_READONLY))
        return -err_perm;
    if ((parent_inode.i_mode_ & 01000) && cur_task && cur_task->is_ring3_ &&
        cur_task->euid_ != 0)
    {
        if ((u32)cur_task->euid_ != (u32)parent_inode.i_uid_ && (u32)cur_task->euid_ != (u32)target_inode.i_uid_)
            return -err_acces;
    }
    bool is_dir = (target_inode.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFDIR;
    if (is_dir)
    {
        if (!is_ext2_dir_empty(fs, &target_inode))
            return -err_notempty;
        if (parent_inode.i_links_count_ > 2)
            parent_inode.i_links_count_--;
        ext2__write_inode(fs, parent_ino, &parent_inode);
        custody__update_ino(fs, parent_ino, &parent_inode);
    }
    if (ext2__dir_rm_entry(fs, parent_ino, &parent_inode, name) != 0)
        return -err_io;
    if (is_dir)
        target_inode.i_links_count_ = 0;
    else if (target_inode.i_links_count_ > 0)
        target_inode.i_links_count_--;
    struct ext2_incore_inode *live = ext2__find_incore__(fs, target_ino);
    if (target_inode.i_links_count_ == 0)
    {
        if (live && live->refcount_ > 0)
        {
            live->inode_.i_links_count_ = 0;
            live->is_unlinked_ = true;
            ext2__write_inode(fs, target_ino, &live->inode_);
        }
        else
        {
            ext2__inode_trunc(fs, target_ino, &target_inode);
            ext2__free_inode(fs, target_ino, is_dir);
        }
    }
    else
    {
        if (live)
            live->inode_.i_links_count_ = target_inode.i_links_count_;
        ext2__write_inode(fs, target_ino, &target_inode);
    }
    ext2__flush_meta_locked(fs);
    custody__inval_prefix(fs, path);
    if (target_type == EXT2_FT_SYMLINK)
        custody__clear();
    return 0;
}
static int ext2__unlink(struct vfs_mount *mount, const char *path)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__unlink__(mount, path);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
// locked ->
static int ext2__rename__(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    char old_parent[256];
    char old_name[256];
    char new_parent[256];
    char new_name[256];
    ext2__split_path(old_path, old_parent, old_name);
    ext2__split_path(new_path, new_parent, new_name);
    u32 p_old_ino = 0;
    u32 p_new_ino = 0;
    struct ext2_inode p_old_inode;
    struct ext2_inode p_new_inode;
    int ores = ext2__resolve_path(fs, old_parent, &p_old_ino, &p_old_inode);
    if (ores != 0)
        return ores;
    int nres = ext2__resolve_path(fs, new_parent, &p_new_ino, &p_new_inode);
    if (nres != 0)
        return nres;
    if ((p_old_inode.i_mode_ & 0170000U) != EXT2_S_IFDIR || (p_new_inode.i_mode_ & 0170000U) != EXT2_S_IFDIR)
        return -err_notdir;
    if (ext2__check_perm(&p_old_inode, O_WRONLY, cur_task) != 0)
        return -err_acces;
    if (ext2__check_perm(&p_new_inode, O_WRONLY, cur_task) != 0)
        return -err_acces;
    if ((p_old_inode.i_flags_ | p_new_inode.i_flags_) & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
        return -err_perm;
    u32 target_ino = 0;
    u8 target_type = 0;
    if (ext2__grp_dir(fs, &p_old_inode, old_name, &target_ino, &target_type) != 0)
        return -err_noent;
    if (target_type == EXT2_FT_DIR && p_old_ino != p_new_ino)
    {
        u32 walk_ino = p_new_ino;
        for (int depth = 0; depth < 64 && walk_ino >= EXT2_ROOT_INO; depth++)
        {
            if (walk_ino == target_ino)
                return -err_inval;
            if (walk_ino == EXT2_ROOT_INO)
                break;
            struct ext2_inode w_inode;
            if (ext2__read_inode(fs, walk_ino, &w_inode) != 0)
                break;
            u32 up_ino = 0;
            if (ext2__grp_dir(fs, &w_inode, "..", &up_ino, 0) != 0 || up_ino == walk_ino)
                break;
            walk_ino = up_ino;
        }
    }
    struct ext2_inode target_inode;
    if (ext2__read_inode(fs, target_ino, &target_inode) == 0)
    {
        if (target_inode.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_READONLY))
            return -err_perm;
        if ((p_old_inode.i_mode_ & 01000) && cur_task && cur_task->is_ring3_ &&
            cur_task->euid_ != 0)
        {
            if ((u32)cur_task->euid_ != (u32)p_old_inode.i_uid_ &&
                (u32)cur_task->euid_ != (u32)target_inode.i_uid_)
                return -err_acces;
        }
    }
    u32 dest_ino = 0;
    u8 dest_type = 0;
    bool is_overwrite = false;
    struct ext2_inode dest_inode;
    memset(&dest_inode, 0, sizeof(dest_inode));
    if (ext2__grp_dir(fs, &p_new_inode, new_name, &dest_ino, &dest_type) == 0)
    {
        if (dest_ino == target_ino)
            return 0;
        if (target_type == EXT2_FT_DIR && dest_type != EXT2_FT_DIR)
            return -err_notdir;
        if (target_type != EXT2_FT_DIR && dest_type == EXT2_FT_DIR)
            return -err_isdir;
        if (ext2__read_inode(fs, dest_ino, &dest_inode) != 0)
            return -err_io;
        if (dest_inode.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_READONLY))
            return -err_perm;
        if ((p_new_inode.i_mode_ & 01000) && cur_task && cur_task->is_ring3_ &&
            cur_task->euid_ != 0)
        {
            if ((u32)cur_task->euid_ != (u32)p_new_inode.i_uid_ && (u32)cur_task->euid_ != (u32)dest_inode.i_uid_)
                return -err_acces;
        }
        if (dest_type == EXT2_FT_DIR && !is_ext2_dir_empty(fs, &dest_inode))
            return -err_notempty;
        if (ext2__dir_replace_entry(fs, &p_new_inode, new_name, target_ino, target_type) != 0)
            return -err_io;
        is_overwrite = true;
    }
    if (!is_overwrite && ext2__dir_add_entry(fs, p_new_ino, &p_new_inode, new_name, target_ino, target_type) != 0)
        return -err_nospc;
    if (p_old_ino == p_new_ino)
        ext2__read_inode(fs, p_old_ino, &p_old_inode);
    ext2__dir_rm_entry(fs, p_old_ino, &p_old_inode, old_name);
    if (is_overwrite)
    {
        struct ext2_incore_inode *dic = ext2__find_incore__(fs, dest_ino);
        struct ext2_inode *din = dic ? &dic->inode_ : &dest_inode;
        if (dest_type == EXT2_FT_DIR)
        {
            din->i_links_count_ = 0;
            if (p_new_inode.i_links_count_ > 2)
                p_new_inode.i_links_count_--;
            ext2__write_inode(fs, p_new_ino, &p_new_inode);
            custody__update_ino(fs, p_new_ino, &p_new_inode);
        }
        else if (din->i_links_count_ > 0)
        {
            din->i_links_count_--;
        }
        if (din->i_links_count_ == 0)
        {
            if (dic && dic->refcount_ > 0)
            {
                dic->is_unlinked_ = true;
                dic->is_dirty_ = true;
                ext2__write_inode(fs, dest_ino, din);
            }
            else
            {
                ext2__inode_trunc(fs, dest_ino, din);
                ext2__free_inode(fs, dest_ino, dest_type == EXT2_FT_DIR);
            }
        }
        else
        {
            if (dic)
                dic->is_dirty_ = true;
            ext2__write_inode(fs, dest_ino, din);
        }
    }
    if (target_type == EXT2_FT_DIR && p_old_ino != p_new_ino)
    {
        struct ext2_inode dir_ino_data;
        if (ext2__read_inode(fs, target_ino, &dir_ino_data) == 0)
        {
            u32 dir_block = ext2__fetch_blk_lba(fs, &dir_ino_data, 0);
            if (dir_block != 0)
            {
                u8 *bbuf = (u8 *)malloc_kern(fs->blk_sz_);
                if (bbuf)
                {
                    if (ext2__read_blk(fs, dir_block, bbuf) == 0)
                    {
                        struct ext2_dir_entry_2 *dot = (struct ext2_dir_entry_2 *)bbuf;
                        if (dot->rec_len_ >= sizeof(struct ext2_dir_entry_2) &&
                            dot->rec_len_ <= fs->blk_sz_ - sizeof(struct ext2_dir_entry_2))
                        {
                            struct ext2_dir_entry_2 *dotdot =
                                (struct ext2_dir_entry_2 *)(bbuf + dot->rec_len_);
                            dotdot->inode_ = p_new_ino;
                            ext2__write_blk(fs, dir_block, bbuf);
                        }
                    }
                    mfree_kern(bbuf);
                }
            }
        }
        if (p_old_inode.i_links_count_ > 2)
            p_old_inode.i_links_count_--;
        ext2__write_inode(fs, p_old_ino, &p_old_inode);
        custody__update_ino(fs, p_old_ino, &p_old_inode);
        p_new_inode.i_links_count_++;
        ext2__write_inode(fs, p_new_ino, &p_new_inode);
        custody__update_ino(fs, p_new_ino, &p_new_inode);
    }
    ext2__flush_meta_locked(fs);
    if (target_type == EXT2_FT_SYMLINK)
        custody__clear();
    else
    {
        custody__inval_prefix(fs, old_path);
        custody__inval_prefix(fs, new_path);
    }
    return 0;
}
static int ext2__rename(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__rename__(mount, old_path, new_path);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
// locked ->
static void ext2__commit_inode__(struct ext2_fs_info *fs, const char *path, u32 ino, const struct ext2_inode *inode)
{
    ext2__write_inode(fs, ino, inode);
    struct ext2_incore_inode *live = ext2__find_incore__(fs, ino);
    if (live)
        live->inode_ = *inode;
    custody__update_ino(fs, ino, inode);
    custody__insert(fs, path, ino, inode);
}
static int ext2__chmod(struct vfs_mount *mount, const char *path, u32 mode)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    irq_flags_t lflags;
    spin_lock_irqsave(&fs->lock_, &lflags);
    u32 ino = 0;
    struct ext2_inode inode;
    int rres = ext2__resolve_path(fs, path, &ino, &inode);
    if (rres != 0)
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return rres;
    }
    if (inode.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        (u32)cur_task->euid_ != (u32)inode.i_uid_)
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        mode &= ~06000U;
    inode.i_mode_ = (u16)((inode.i_mode_ & ~07777U) | (mode & 07777U));
    inode.i_mtime_ = ext2__fetch_unix_time();
    ext2__commit_inode__(fs, path, ino, &inode);
    spin_unlock_irqrestore(&fs->lock_, lflags);
    return 0;
}
static int ext2__chown(struct vfs_mount *mount, const char *path, u32 uid, u32 gid)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    irq_flags_t lflags;
    spin_lock_irqsave(&fs->lock_, &lflags);
    u32 ino = 0;
    struct ext2_inode inode;
    int rres = ext2__resolve_path(fs, path, &ino, &inode);
    if (rres != 0)
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return rres;
    }
    if (inode.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return -err_perm;
    }
    if (uid != (u32)-1)
        inode.i_uid_ = (u16)uid;
    if (gid != (u32)-1)
        inode.i_gid_ = (u16)gid;
    inode.i_mode_ &= (u16)~06000U;
    inode.i_mtime_ = ext2__fetch_unix_time();
    ext2__commit_inode__(fs, path, ino, &inode);
    spin_unlock_irqrestore(&fs->lock_, lflags);
    return 0;
}
static int ext2__get_flags(struct vfs_mount *mount, const char *path, u32 *out_flags)
{
    if (!mount || !mount->fs_data_ || !out_flags)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    irq_flags_t lflags;
    spin_lock_irqsave(&fs->lock_, &lflags);
    u32 ino = 0;
    struct ext2_inode inode;
    int rres = ext2__resolve_path(fs, path, &ino, &inode);
    if (rres == 0)
        *out_flags = inode.i_flags_;
    spin_unlock_irqrestore(&fs->lock_, lflags);
    return rres;
}
static int ext2__set_flags(struct vfs_mount *mount, const char *path, u32 new_flags)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    irq_flags_t lflags;
    spin_lock_irqsave(&fs->lock_, &lflags);
    u32 ino = 0;
    struct ext2_inode inode;
    int rres = ext2__resolve_path(fs, path, &ino, &inode);
    if (rres != 0)
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return rres;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        if ((u32)cur_task->euid_ != (u32)inode.i_uid_)
        {
            spin_unlock_irqrestore(&fs->lock_, lflags);
            return -err_perm;
        }
        u32 root_only = TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND;
        if (((inode.i_flags_ ^ new_flags) & root_only) != 0)
        {
            spin_unlock_irqrestore(&fs->lock_, lflags);
            return -err_perm;
        }
    }
    u32 allowed = TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_NODUMP | TRIESTA_FL_HIDDEN | TRIESTA_FL_SYSTEM | TRIESTA_FL_READONLY;
    inode.i_flags_ = (inode.i_flags_ & ~allowed) | (new_flags & allowed);
    ext2__commit_inode__(fs, path, ino, &inode);
    spin_unlock_irqrestore(&fs->lock_, lflags);
    return 0;
}
static int ext2__utime(struct vfs_mount *mount, const char *path, u32 atime, u32 mtime)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    irq_flags_t lflags;
    spin_lock_irqsave(&fs->lock_, &lflags);
    u32 ino = 0;
    struct ext2_inode inode;
    int rres = ext2__resolve_path(fs, path, &ino, &inode);
    if (rres != 0)
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return rres;
    }
    if (inode.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_READONLY))
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        (u32)cur_task->euid_ != (u32)inode.i_uid_ && ext2__check_perm(&inode, O_WRONLY, cur_task) != 0)
    {
        spin_unlock_irqrestore(&fs->lock_, lflags);
        return -err_acces;
    }
    u32 now = ext2__fetch_unix_time();
    inode.i_atime_ = atime ? atime : now;
    inode.i_mtime_ = mtime ? mtime : now;
    ext2__commit_inode__(fs, path, ino, &inode);
    spin_unlock_irqrestore(&fs->lock_, lflags);
    return 0;
}
// locked ->
static int ext2__stat__(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    if (!mount || !mount->fs_data_ || !out_st)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    u32 ino = 0;
    struct ext2_inode inode;
    int sres = ext2__resolve_path(fs, path, &ino, &inode);
    if (sres != 0)
        return sres;
    out_st->size_ = inode.i_size_;
    out_st->is_dir_ = ((inode.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFDIR) ? 1 : 0;
    out_st->mode_ = inode.i_mode_;
    out_st->uid_ = inode.i_uid_;
    out_st->gid_ = inode.i_gid_;
    out_st->mtime_ = inode.i_mtime_;
    out_st->st_dev_ = (u32)(fs->drive_ + 1);
    out_st->st_ino_ = ino;
    out_st->st_nlink_ = inode.i_links_count_;
    return 0;
}
// locked ->
static int ext2__lstat__(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    if (!mount || !mount->fs_data_ || !out_st)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    u32 ino = 0;
    struct ext2_inode inode;
    int sres = ext2__resolve_path_ex(fs, path, false, 0, &ino, &inode, 0, 0);
    if (sres != 0)
        return sres;
    out_st->size_ = inode.i_size_;
    out_st->is_dir_ = ((inode.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFDIR) ? 1 : 0;
    out_st->mode_ = inode.i_mode_;
    out_st->uid_ = inode.i_uid_;
    out_st->gid_ = inode.i_gid_;
    out_st->mtime_ = inode.i_mtime_;
    out_st->st_dev_ = (u32)(fs->drive_ + 1);
    out_st->st_ino_ = ino;
    out_st->st_nlink_ = inode.i_links_count_;
    return 0;
}
// locked ->
static int ext2__link__(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    u32 target_ino = 0;
    struct ext2_inode target_inode;
    int ores = ext2__resolve_path_ex(fs, old_path, false, 0, &target_ino, &target_inode, 0, 0);
    if (ores != 0)
        return ores;
    if ((target_inode.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFDIR)
        return -err_perm;
    if (target_inode.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
        return -err_perm;
    char new_parent[256];
    char new_name[256];
    ext2__split_path(new_path, new_parent, new_name);
    if (new_name[0] == '\0')
        return -err_inval;
    u32 parent_ino = 0;
    struct ext2_inode parent_inode;
    int pres = ext2__resolve_path(fs, new_parent, &parent_ino, &parent_inode);
    if (pres != 0)
        return pres;
    if ((parent_inode.i_mode_ & EXT2_S_IFMT) != EXT2_S_IFDIR)
        return -err_notdir;
    if (ext2__check_perm(&parent_inode, O_WRONLY, cur_task) != 0)
        return -err_acces;
    if (is_ext2_write_blocked(parent_inode.i_flags_, true))
        return -err_perm;
    u32 dummy_ino = 0;
    u8 dummy_type = 0;
    if (ext2__grp_dir(fs, &parent_inode, new_name, &dummy_ino, &dummy_type) == 0)
        return -err_exist;
    if (target_inode.i_links_count_ >= 0xFFF0U)
        return -err_mlink;
    u8 ftype = EXT2_FT_REG_FILE;
    if ((target_inode.i_mode_ & EXT2_S_IFMT) == EXT2_S_IFLNK)
        ftype = EXT2_FT_SYMLINK;
    if (ext2__dir_add_entry(fs, parent_ino, &parent_inode, new_name, target_ino, ftype) != 0)
        return -err_nospc;
    target_inode.i_links_count_++;
    target_inode.i_ctime_ = ext2__fetch_unix_time();
    ext2__commit_inode__(fs, old_path, target_ino, &target_inode);
    custody__inval_prefix(fs, new_path);
    return 0;
}
// locked ->
static int ext2__symlink__(struct vfs_mount *mount, const char *target, const char *link_path)
{
    if (!mount || !mount->fs_data_ || !target || !link_path)
        return -err_inval;
    usize tlen = strlen(target);
    if (tlen == 0)
        return -err_noent;
    if (tlen > 1023U)
        return -err_nametoolong;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    char parent_path[256];
    char name[256];
    ext2__split_path(link_path, parent_path, name);
    if (name[0] == '\0')
        return -err_inval;
    u32 parent_ino = 0;
    struct ext2_inode parent_inode;
    int pres = ext2__resolve_path(fs, parent_path, &parent_ino, &parent_inode);
    if (pres != 0)
        return pres;
    if ((parent_inode.i_mode_ & EXT2_S_IFMT) != EXT2_S_IFDIR)
        return -err_notdir;
    if (ext2__check_perm(&parent_inode, O_WRONLY, cur_task) != 0)
        return -err_acces;
    if (is_ext2_write_blocked(parent_inode.i_flags_, true))
        return -err_perm;
    u32 dummy_ino = 0;
    u8 dummy_type = 0;
    if (ext2__grp_dir(fs, &parent_inode, name, &dummy_ino, &dummy_type) == 0)
        return -err_exist;
    u32 new_ino = ext2__alloc_inode(fs, false);
    if (new_ino == 0)
        return -err_nospc;
    struct ext2_inode new_inode;
    memset(&new_inode, 0, sizeof(new_inode));
    new_inode.i_mode_ = (u16)(EXT2_S_IFLNK | 0777U);
    new_inode.i_uid_ = cur_task ? (u16)cur_task->euid_ : 0;
    new_inode.i_gid_ = cur_task ? (u16)cur_task->gid_ : 0;
    new_inode.i_links_count_ = 1;
    new_inode.i_mtime_ = ext2__fetch_unix_time();
    new_inode.i_ctime_ = new_inode.i_mtime_;
    if (tlen <= sizeof(new_inode.i_block_))
    {
        new_inode.i_size_ = (u32)tlen;
        new_inode.i_blocks_ = 0;
        memcpy(new_inode.i_block_, target, tlen);
    }
    else
    {
        new_inode.i_size_ = 0;
        int w = ext2__inode_write_data(fs, new_ino, &new_inode, 0, (u32)tlen, (const u8 *)target);
        if (w < 0 || (usize)w != tlen)
        {
            ext2__inode_trunc(fs, new_ino, &new_inode);
            ext2__free_inode(fs, new_ino, false);
            return -err_nospc;
        }
    }
    ext2__write_inode(fs, new_ino, &new_inode);
    if (ext2__dir_add_entry(fs, parent_ino, &parent_inode, name, new_ino, EXT2_FT_SYMLINK) != 0)
    {
        ext2__inode_trunc(fs, new_ino, &new_inode);
        ext2__free_inode(fs, new_ino, false);
        return -err_nospc;
    }
    ext2__flush_meta_locked(fs);
    custody__inval_prefix(fs, link_path);
    return 0;
}
// locked ->
static int ext2__readlink__(struct vfs_mount *mount, const char *path, char *out_buf, int max_len)
{
    if (!mount || !mount->fs_data_ || !out_buf || max_len <= 0)
        return -err_inval;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    u32 ino = 0;
    struct ext2_inode inode;
    int rres = ext2__resolve_path_ex(fs, path, false, 0, &ino, &inode, 0, 0);
    if (rres != 0)
        return rres;
    if ((inode.i_mode_ & EXT2_S_IFMT) != EXT2_S_IFLNK)
        return -err_inval;
    char tmp[1024];
    int n = ext2__read_symlink_target(fs, &inode, tmp, sizeof(tmp));
    if (n < 0)
        return n;
    int copy_n = (n < max_len) ? n : max_len;
    memcpy(out_buf, tmp, (usize)copy_n);
    return copy_n;
}
static int ext2__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__readdir__(mount, path, entries, max_entries);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
static int ext2__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__stat__(mount, path, out_st);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
static int ext2__lstat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__lstat__(mount, path, out_st);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
static int ext2__link(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__link__(mount, old_path, new_path);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
static int ext2__symlink(struct vfs_mount *mount, const char *target, const char *link_path)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__symlink__(mount, target, link_path);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
static int ext2__readlink(struct vfs_mount *mount, const char *path, char *out_buf, int max_len)
{
    smp_spinlock_t *lk = ext2__mnt_lock(mount);
    irq_flags_t lflags;
    spin_lock_irqsave(lk, &lflags);
    int res = ext2__readlink__(mount, path, out_buf, max_len);
    spin_unlock_irqrestore(lk, lflags);
    return res;
}
static void ext2__sync(struct vfs_mount *mount)
{
    if (!mount || !mount->fs_data_)
        return;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    irq_flags_t lflags;
    spin_lock_irqsave(&fs->lock_, &lflags);
    for (int i = 0; i < EXT2_INCORE_MAX; i++)
    {
        u32 ino = 0;
        struct ext2_inode copy;
        bool is_flush = false;
        irq_flags_t iflags;
        spin_lock_irqsave(&ext2_icache_lock__, &iflags);
        if (ext2_icache__[i].is_used_ && ext2_icache__[i].fs_ == fs && ext2_icache__[i].is_dirty_)
        {
            ino = ext2_icache__[i].ino_;
            copy = ext2_icache__[i].inode_;
            ext2_icache__[i].is_dirty_ = false;
            is_flush = true;
        }
        spin_unlock_irqrestore(&ext2_icache_lock__, iflags);
        if (is_flush)
            ext2__write_inode(fs, ino, &copy);
    }
    ext2__flush_meta_locked(fs);
    spin_unlock_irqrestore(&fs->lock_, lflags);
}
static void ext2__unmount(struct vfs_mount *mount)
{
    if (!mount || !mount->fs_data_)
        return;
    ext2__sync(mount);
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    mount->fs_data_ = 0;
    custody__inval_prefix(fs, "/");
    irq_flags_t iflags;
    spin_lock_irqsave(&ext2_icache_lock__, &iflags);
    for (int i = 0; i < EXT2_INCORE_MAX; i++)
    {
        if (ext2_icache__[i].is_used_ && ext2_icache__[i].fs_ == fs)
            ext2__icache_drop_locked__(&ext2_icache__[i]);
    }
    spin_unlock_irqrestore(&ext2_icache_lock__, iflags);
    if (fs->dir_scratch_)
        mfree_kern(fs->dir_scratch_);
    if (fs->bgd_dirty_)
        mfree_kern(fs->bgd_dirty_);
    if (fs->bgd_)
        mfree_kern(fs->bgd_);
    mfree_kern(fs);
}
static int ext2__statvfs(struct vfs_mount *mount, u64 *out_bsize, u64 *out_blocks, u64 *out_bfree, u64 *out_bavail, u64 *out_files, u64 *out_ffree)
{
    if (!mount || !mount->fs_data_)
        return -err_nodev;
    struct ext2_fs_info *fs = (struct ext2_fs_info *)mount->fs_data_;
    irq_flags_t lflags;
    spin_lock_irqsave(&fs->lock_, &lflags);
    u64 bfree = fs->sb_.s_free_blocks_count_;
    u64 rblks = fs->sb_.s_r_blocks_count_;
    u64 bavail = (bfree > rblks) ? (bfree - rblks) : 0;
    if (out_bsize)
        *out_bsize = fs->blk_sz_;
    if (out_blocks)
        *out_blocks = fs->sb_.s_blocks_count_;
    if (out_bfree)
        *out_bfree = bfree;
    if (out_bavail)
        *out_bavail = bavail;
    if (out_files)
        *out_files = fs->sb_.s_inodes_count_;
    if (out_ffree)
        *out_ffree = fs->sb_.s_free_inodes_count_;
    spin_unlock_irqrestore(&fs->lock_, lflags);
    return 0;
}
struct vfs_fs_ops ext2_fs_ops__ =
    {
        .name_ = "ext2",
        .mount_ = ext2__mount,
        .unmount_ = ext2__unmount,
        .sync_ = ext2__sync,
        .open_node_ = ext2__open_node,
        .readdir_ = ext2__readdir,
        .mkdir_ = ext2__mkdir,
        .mkdir_mode_ = ext2__mkdir_mode,
        .unlink_ = ext2__unlink,
        .rename_ = ext2__rename,
        .stat_ = ext2__stat,
        .chmod_ = ext2__chmod,
        .chown_ = ext2__chown,
        .get_flags_ = ext2__get_flags,
        .set_flags_ = ext2__set_flags,
        .utime_ = ext2__utime,
        .link_ = ext2__link,
        .symlink_ = ext2__symlink,
        .readlink_ = ext2__readlink,
        .lstat_ = ext2__lstat,
        .statvfs_ = ext2__statvfs};

// end