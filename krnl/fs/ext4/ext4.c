// ext4.c
// last updated: 20/12/2026
#include "ext4_internal.h"
#include "posix/errno.h"
#include "arch/smp.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "mm/heap.h"
#include "security/sandbox.h"
smp_spinlock_t ext4_lock__ = SMP_SPINLOCK_INIT;
static inline smp_spinlock_t *ext4_mnt_lock(struct vfs_mount *mount)
{
    return (mount && mount->fs_data_) ? &((struct ext4_fs_info *)mount->fs_data_)->lock_ : &ext4_lock__;
}
static inline u32 ext4_stat_size32(const struct ext4_inode *in)
{
    u64 sz = ext4__inode_size(in);
    return (sz > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (u32)sz;
}
static void ext4_init_new_inode(struct ext4_fs_info *fs, struct ext4_inode *in, u32 ino, u16 mode, bool use_extents)
{
    memset(in, 0, sizeof(*in));
    in->i_mode_ = mode;
    u32 uid = (cur_task && cur_task->is_ring3_) ? (u32)cur_task->euid_ : 0U;
    u32 gid = (cur_task && cur_task->is_ring3_) ? (u32)cur_task->egid_ : 0U;
    ext4__inode_set_uid(in, uid);
    ext4__inode_set_gid(in, gid);
    u32 now = vfs__fetch_unix_time();
    in->i_atime_ = now;
    in->i_ctime_ = now;
    in->i_mtime_ = now;
    in->i_crtime_ = now;
    in->i_generation_ = (now ^ (ino * 2654435761U)) | 1U;
    if (fs->inode_sz_ >= 160U)
        in->i_extra_isize_ = (fs->sb_.s_want_extra_isize_ >= 32U) ? fs->sb_.s_want_extra_isize_ : 32U;
    if (use_extents && fs->has_extents_)
    {
        in->i_flags_ = EXT4_FL_EXTENTS;
        struct ext4_extent_header *eh = (struct ext4_extent_header *)in->i_block_;
        eh->eh_magic_ = EXT4_EXT_MAGIC;
        eh->eh_entries_ = 0;
        eh->eh_max_ = 4U;
        eh->eh_depth_ = 0;
        eh->eh_generation_ = 0;
    }
}
static int ext4__node_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    if (!node || !node->ptr_ || !buf)
        return -err_badf;
    struct ext4_file_handle *fh = (struct ext4_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext4_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    if (!fh->ic_)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    int r = ext4__inode_read_data(fh->fs_, fh->ino_, &fh->ic_->inode_, off, sz, buf);
    spin_unlock_irqrestore(lk, flags);
    return r;
}
static int ext4__node_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    if (!node || !node->ptr_ || !buf)
        return -err_badf;
    struct ext4_file_handle *fh = (struct ext4_file_handle *)node->ptr_;
    if (fh->fs_ && fh->fs_->is_ro_forced_)
        return -err_rofs;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext4_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    if (!fh->ic_)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    if (is_ext4_write_blocked(fh->ic_->inode_.i_flags_, (node->flags_ & O_APPEND) != 0))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (node->flags_ & O_APPEND)
        off = ext4__inode_size(&fh->ic_->inode_);
    int w = ext4__inode_write_data(fh->fs_, fh->ino_, &fh->ic_->inode_, off, sz, buf);
    if (w > 0)
    {
        if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && (fh->ic_->inode_.i_mode_ & 06000U))
            fh->ic_->inode_.i_mode_ &= (u16)~06000U;
        fh->ic_->is_dirty_ = true;
        node->size_ = ext4__inode_size(&fh->ic_->inode_);
        node->mtime_ = fh->ic_->inode_.i_mtime_;
    }
    spin_unlock_irqrestore(lk, flags);
    return w;
}
static int ext4__node_truncate(struct vfs_node *node, u64 new_sz)
{
    if (!node || !node->ptr_)
        return -err_badf;
    if ((i64)new_sz < 0 || new_sz > 0x7FFFFFFFULL)
        return -err_inval;
    struct ext4_file_handle *fh = (struct ext4_file_handle *)node->ptr_;
    if (fh->fs_ && fh->fs_->is_ro_forced_)
        return -err_rofs;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext4_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext4_incore_inode *ic = fh->ic_;
    if (!ic)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    if ((ic->inode_.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_isdir;
    }
    if (is_ext4_write_blocked(ic->inode_.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    ext4__inode_trunc_to(fh->fs_, fh->ino_, &ic->inode_, new_sz);
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && (ic->inode_.i_mode_ & 06000U))
        ic->inode_.i_mode_ &= (u16)~06000U;
    ic->is_dirty_ = true;
    ext4__write_inode_raw(fh->fs_, fh->ino_, &ic->inode_, ic->raw_tail_);
    ext4__flush_meta_locked(fh->fs_);
    node->size_ = ext4__inode_size(&ic->inode_);
    node->mtime_ = ic->inode_.i_mtime_;
    spin_unlock_irqrestore(lk, flags);
    return 0;
}
static int ext4__node_fchmod(struct vfs_node *node, u32 mode)
{
    if (!node || !node->ptr_)
        return -err_badf;
    struct ext4_file_handle *fh = (struct ext4_file_handle *)node->ptr_;
    if (fh->fs_ && fh->fs_->is_ro_forced_)
        return -err_rofs;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext4_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext4_incore_inode *ic = fh->ic_;
    if (!ic)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && cur_task->euid_ != (int)ext4__inode_uid(&ic->inode_))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (ic->inode_.i_flags_ & (EXT4_FL_IMMUTABLE | EXT4_FL_APPEND))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    u32 clean = mode & 07777U;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && cur_task->egid_ != (int)ext4__inode_gid(&ic->inode_))
        clean &= ~02000U;
    ic->inode_.i_mode_ = (u16)((ic->inode_.i_mode_ & EXT4_S_IFMT) | clean);
    ic->inode_.i_ctime_ = vfs__fetch_unix_time();
    ic->is_dirty_ = true;
    ext4__write_inode_raw(fh->fs_, fh->ino_, &ic->inode_, ic->raw_tail_);
    node->mode_ = ic->inode_.i_mode_;
    if ((ic->inode_.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR)
        ext4__pcache_inval_fs(fh->fs_);
    spin_unlock_irqrestore(lk, flags);
    return 0;
}
static int ext4__node_fchown(struct vfs_node *node, u32 uid, u32 gid)
{
    if (!node || !node->ptr_)
        return -err_badf;
    struct ext4_file_handle *fh = (struct ext4_file_handle *)node->ptr_;
    if (fh->fs_ && fh->fs_->is_ro_forced_)
        return -err_rofs;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext4_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext4_incore_inode *ic = fh->ic_;
    if (!ic)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (ic->inode_.i_flags_ & (EXT4_FL_IMMUTABLE | EXT4_FL_APPEND))
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_perm;
    }
    if (uid != (u32)-1)
        ext4__inode_set_uid(&ic->inode_, uid);
    if (gid != (u32)-1)
        ext4__inode_set_gid(&ic->inode_, gid);
    ic->inode_.i_mode_ &= (u16)~06000U;
    ic->inode_.i_ctime_ = vfs__fetch_unix_time();
    ic->is_dirty_ = true;
    ext4__write_inode_raw(fh->fs_, fh->ino_, &ic->inode_, ic->raw_tail_);
    node->uid_ = ext4__inode_uid(&ic->inode_);
    node->gid_ = ext4__inode_gid(&ic->inode_);
    node->mode_ = ic->inode_.i_mode_;
    if ((ic->inode_.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR)
        ext4__pcache_inval_fs(fh->fs_);
    spin_unlock_irqrestore(lk, flags);
    return 0;
}
static int ext4__node_stat(struct vfs_node *node, struct stat *out_st)
{
    if (!node || !node->ptr_ || !out_st)
        return -err_badf;
    struct ext4_file_handle *fh = (struct ext4_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext4_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext4_incore_inode *ic = fh->ic_;
    if (!ic)
    {
        spin_unlock_irqrestore(lk, flags);
        return -err_badf;
    }
    struct ext4_inode in = ic->inode_;
    u32 ino = fh->ino_;
    u32 dev = fh->fs_ ? (u32)fh->fs_->drive_ : 1U;
    spin_unlock_irqrestore(lk, flags);
    out_st->size_ = ext4__inode_size(&in);
    out_st->is_dir_ = ((in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR) ? 1 : 0;
    out_st->mode_ = in.i_mode_;
    out_st->uid_ = ext4__inode_uid(&in);
    out_st->gid_ = ext4__inode_gid(&in);
    out_st->mtime_ = in.i_mtime_;
    out_st->st_dev_ = dev;
    out_st->st_ino_ = ino;
    out_st->st_nlink_ = in.i_links_count_;
    return 0;
}
static void ext4__node_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct ext4_file_handle *fh = (struct ext4_file_handle *)node->ptr_;
    smp_spinlock_t *lk = fh->fs_ ? &fh->fs_->lock_ : &ext4_lock__;
    irq_flags_t flags;
    spin_lock_irqsave(lk, &flags);
    struct ext4_incore_inode *ic = fh->ic_;
    if (ic)
    {
        bool should_free = false;
        bool was_dirty = false;
        irq_flags_t iflags;
        spin_lock_irqsave(&ext4_icache_lock__, &iflags);
        if (ic->refcount_ > 0)
            ic->refcount_--;
        bool is_last = (ic->refcount_ <= 0);
        if (is_last && ic->is_dirty_ && !ic->is_unlinked_)
        {
            ic->is_dirty_ = false;
            was_dirty = true;
        }
        if (is_last && ic->is_unlinked_)
            should_free = true;
        spin_unlock_irqrestore(&ext4_icache_lock__, iflags);
        if (was_dirty)
            ext4__write_inode_raw(fh->fs_, fh->ino_, &ic->inode_, ic->raw_tail_);
        if (should_free)
        {
            if (!is_ext4_fast_symlink(&ic->inode_))
                ext4__inode_trunc_to(fh->fs_, fh->ino_, &ic->inode_, 0);
            ic->inode_.i_links_count_ = 0;
            ic->inode_.i_dtime_ = vfs__fetch_unix_time();
            ext4__write_inode_raw(fh->fs_, fh->ino_, &ic->inode_, ic->raw_tail_);
            ext4__free_inode(fh->fs_, fh->ino_, (ic->inode_.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR);
            was_dirty = true;
        }
        if (is_last)
        {
            spin_lock_irqsave(&ext4_icache_lock__, &iflags);
            if (ic->refcount_ <= 0)
                ext4__icache_drop_locked__(ic);
            spin_unlock_irqrestore(&ext4_icache_lock__, iflags);
        }
        if (was_dirty)
            ext4__flush_meta_locked(fh->fs_);
    }
    mfree_kern(node->ptr_);
    node->ptr_ = 0;
    spin_unlock_irqrestore(lk, flags);
}
bool is_ext4_sb_valid(const struct ext4_superblock *sb, u64 *out_tot, u64 *out_free, u32 *out_blk_sz, u32 *out_ino_sz, u32 *out_desc_sz, u32 *out_ng, u32 *out_bgd_blks)
{
    if (!sb || sb->s_magic_ != EXT4_MAGIC || sb->s_log_block_size_ > 2U ||
        sb->s_blocks_per_group_ == 0 || sb->s_inodes_per_group_ == 0 ||
        sb->s_inodes_count_ < 11U)
        return false;
    bool has_ext4_feat = ((sb->s_feature_compat_ & EXT4_COMPAT_HAS_JOURNAL) != 0) ||
                         ((sb->s_feature_incompat_ & ~EXT4_INCOMPAT_FILETYPE) != 0) ||
                         ((sb->s_feature_ro_compat_ & ~(EXT4_RO_COMPAT_SPARSE_SUPER | EXT4_RO_COMPAT_LARGE_FILE)) != 0);
    if (!has_ext4_feat)
        return false;
    if ((sb->s_feature_incompat_ & ~EXT4_INCOMPAT_SUPPORTED) != 0)
        return false;
    bool has_csum = (sb->s_feature_ro_compat_ & EXT4_RO_COMPAT_METADATA_CSUM) != 0;
    if (has_csum)
    {
        if (sb->s_checksum_type_ != 1U)
            return false;
        if (ext4__sb_csum(sb) != sb->s_checksum_)
            return false;
    }
    bool has_64bit = (sb->s_feature_incompat_ & EXT4_INCOMPAT_64BIT) != 0;
    u64 tot_blks = (u64)sb->s_blocks_count_lo_;
    u64 free_blks = (u64)sb->s_free_blocks_count_lo_;
    if (has_64bit)
    {
        tot_blks |= ((u64)sb->s_blocks_count_hi_ << 32);
        free_blks |= ((u64)sb->s_free_blocks_count_hi_ << 32);
    }
    u32 blk_sz = 1024U << sb->s_log_block_size_;
    u32 spb = blk_sz / 512U;
    if (tot_blks == 0 || (u64)sb->s_first_data_block_ >= tot_blks ||
        tot_blks > (0xFFFFFFFFFFFFFFFFULL / (u64)spb))
        return false;
    if (sb->s_blocks_per_group_ > blk_sz * 8U || sb->s_inodes_per_group_ > blk_sz * 8U)
        return false;
    u32 inode_sz = (sb->s_rev_level_ >= 1U && sb->s_inode_size_ > 0) ? (u32)sb->s_inode_size_ : 128U;
    if (inode_sz < 128U || inode_sz > blk_sz || inode_sz > EXT4_INODE_RAW_CAP || (inode_sz & (inode_sz - 1U)) != 0)
        return false;
    u32 desc_sz = (has_64bit && sb->s_desc_size_ >= 64U) ? (u32)sb->s_desc_size_ : 32U;
    if (desc_sz != 32U && desc_sz != 64U)
        return false;
    u64 span = tot_blks - (u64)sb->s_first_data_block_;
    u64 ng_u64 = ((span - 1ULL) / (u64)sb->s_blocks_per_group_) + 1ULL;
    if (ng_u64 == 0 || ng_u64 > 65536ULL)
        return false;
    u64 bgd_bytes = ng_u64 * (u64)desc_sz;
    u64 bgd_blks = (bgd_bytes + (u64)blk_sz - 1ULL) / (u64)blk_sz;
    if (bgd_blks == 0 || bgd_blks * (u64)blk_sz > (16ULL * 1024ULL * 1024ULL))
        return false;
    if (out_tot)
        *out_tot = tot_blks;
    if (out_free)
        *out_free = free_blks;
    if (out_blk_sz)
        *out_blk_sz = blk_sz;
    if (out_ino_sz)
        *out_ino_sz = inode_sz;
    if (out_desc_sz)
        *out_desc_sz = desc_sz;
    if (out_ng)
        *out_ng = (u32)ng_u64;
    if (out_bgd_blks)
        *out_bgd_blks = (u32)bgd_blks;
    return true;
}
static int ext4_load_bgds(struct ext4_fs_info *fs)
{
    u64 bgd_blk = (fs->blk_sz_ == 1024U) ? 2ULL : 1ULL;
    for (u32 b = 0; b < fs->bgd_blocks_cnt_; b++)
    {
        if (ext4__read_blk(fs, bgd_blk + (u64)b, fs->bgd_raw_ + ((usize)b * (usize)fs->blk_sz_)) != 0)
            return -err_io;
    }
    if (fs->has_csum_ || fs->has_gdt_csum_)
    {
        for (u32 g = 0; g < fs->num_groups_; g++)
        {
            const u8 *ptr = ext4__bgd_ptr(fs, g);
            if (!ptr)
                return -err_io;
            const struct ext4_bgd *bgd = (const struct ext4_bgd *)ptr;
            if (bgd->bg_checksum_ != ext4__bgd_csum(fs, g, ptr))
                return -err_io;
        }
    }
    return 0;
}
static int ext4__mount(int drive, struct vfs_mount *mount)
{
    u8 sb_buf[1024];
    if (bcache__read_sects(drive, 2, 2, sb_buf) != 0)
        return -err_io;
    struct ext4_superblock *sb = (struct ext4_superblock *)sb_buf;
    u64 tot_blks = 0, free_blks = 0;
    u32 blk_sz = 0, inode_sz = 0, desc_sz = 0, num_groups = 0, bgd_blks = 0;
    if (!is_ext4_sb_valid(sb, &tot_blks, &free_blks, &blk_sz, &inode_sz, &desc_sz, &num_groups, &bgd_blks))
        return -err_inval;
    bool has_csum = (sb->s_feature_ro_compat_ & EXT4_RO_COMPAT_METADATA_CSUM) != 0;
    bool has_64bit = (sb->s_feature_incompat_ & EXT4_INCOMPAT_64BIT) != 0;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)malloc_kern(sizeof(struct ext4_fs_info));
    if (!fs)
        return -err_nomem;
    memset(fs, 0, sizeof(*fs));
    memcpy(&fs->sb_, sb, sizeof(struct ext4_superblock));
    fs->drive_ = drive;
    fs->blk_sz_ = blk_sz;
    fs->sects_per_blk_ = blk_sz / 512U;
    fs->num_groups_ = num_groups;
    fs->inode_sz_ = inode_sz;
    fs->desc_sz_ = desc_sz;
    fs->blocks_count_ = tot_blks;
    fs->free_blocks_count_ = free_blks;
    fs->has_csum_ = has_csum;
    fs->has_64bit_ = has_64bit;
    fs->has_extents_ = (sb->s_feature_incompat_ & EXT4_INCOMPAT_EXTENTS) != 0;
    fs->has_gdt_csum_ = (sb->s_feature_ro_compat_ & EXT4_RO_COMPAT_GDT_CSUM) != 0;
    fs->is_ro_forced_ = ((sb->s_feature_ro_compat_ & ~EXT4_RO_COMPAT_RW_SUPPORTED) != 0);
    if (has_csum)
    {
        if (sb->s_feature_incompat_ & EXT4_INCOMPAT_CSUM_SEED)
            fs->csum_seed_ = sb->s_checksum_seed_;
        else
            fs->csum_seed_ = ext4__crc32c_raw(~0U, sb->s_uuid_, 16);
    }
    fs->bgd_blocks_cnt_ = bgd_blks;
    fs->bgd_raw_ = (u8 *)malloc_kern((usize)((u64)bgd_blks * (u64)blk_sz));
    fs->bgd_dirty_ = (u8 *)malloc_kern((usize)bgd_blks);
    fs->dir_scratch_ = (u8 *)malloc_kern(blk_sz);
    if (!fs->bgd_raw_ || !fs->bgd_dirty_ || !fs->dir_scratch_)
    {
        if (fs->bgd_raw_)
            mfree_kern(fs->bgd_raw_);
        if (fs->bgd_dirty_)
            mfree_kern(fs->bgd_dirty_);
        if (fs->dir_scratch_)
            mfree_kern(fs->dir_scratch_);
        mfree_kern(fs);
        return -err_nomem;
    }
    memset(fs->bgd_dirty_, 0, (usize)bgd_blks);
    if (ext4_load_bgds(fs) != 0)
    {
        mfree_kern(fs->bgd_raw_);
        mfree_kern(fs->bgd_dirty_);
        mfree_kern(fs->dir_scratch_);
        mfree_kern(fs);
        return -err_io;
    }
    if ((fs->sb_.s_feature_compat_ & EXT4_COMPAT_HAS_JOURNAL) &&
        (fs->sb_.s_feature_incompat_ & EXT4_INCOMPAT_RECOVER))
    {
        if (ext4__jbd2_recover(fs) == 0 && ext4_load_bgds(fs) == 0)
        {
            ext4__flush_meta_locked(fs);
            bcache__flush_drive(fs->drive_);
        }
        else
        {
            fs->is_ro_forced_ = true;
        }
    }
    if (fs->is_ro_forced_)
    {
        mount->flags_ |= MNT_RDONLY;
    }
    else if (!(mount->flags_ & MNT_RDONLY))
    {
        fs->sb_.s_state_ &= (u16)~EXT4_VALID_FS;
        fs->is_sb_dirty_ = true;
        ext4__flush_meta_locked(fs);
    }
    mount->fs_data_ = fs;
    return 0;
}
static void ext4__unmount(struct vfs_mount *mount)
{
    if (!mount || !mount->fs_data_)
        return;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    irq_flags_t flags;
    spin_lock_irqsave(&fs->lock_, &flags);
    if (!fs->is_ro_forced_ && !(mount->flags_ & MNT_RDONLY))
    {
        fs->sb_.s_state_ |= EXT4_VALID_FS;
        fs->is_sb_dirty_ = true;
    }
    ext4__flush_meta_locked(fs);
    ext4__icache_inval_fs(fs);
    ext4__pcache_inval_fs(fs);
    bcache__flush_drive(fs->drive_);
    mount->fs_data_ = 0;
    spin_unlock_irqrestore(&fs->lock_, flags);
    if (fs->bgd_raw_)
        mfree_kern(fs->bgd_raw_);
    if (fs->bgd_dirty_)
        mfree_kern(fs->bgd_dirty_);
    if (fs->dir_scratch_)
        mfree_kern(fs->dir_scratch_);
    mfree_kern(fs);
}
static void ext4__sync(struct vfs_mount *mount)
{
    if (!mount || !mount->fs_data_)
        return;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    irq_flags_t flags;
    spin_lock_irqsave(&fs->lock_, &flags);
    irq_flags_t iflags;
    spin_lock_irqsave(&ext4_icache_lock__, &iflags);
    for (int i = 0; i < EXT4_INCORE_MAX; i++)
    {
        if (ext4_icache__[i].fs_ == fs && ext4_icache__[i].is_dirty_ && !ext4_icache__[i].is_unlinked_)
        {
            u32 ino = ext4_icache__[i].ino_;
            struct ext4_inode copy = ext4_icache__[i].inode_;
            u8 raw[EXT4_INODE_RAW_CAP];
            memcpy(raw, ext4_icache__[i].raw_tail_, EXT4_INODE_RAW_CAP);
            ext4_icache__[i].is_dirty_ = false;
            spin_unlock_irqrestore(&ext4_icache_lock__, iflags);
            ext4__write_inode_raw(fs, ino, &copy, raw);
            spin_lock_irqsave(&ext4_icache_lock__, &iflags);
        }
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, iflags);
    ext4__flush_meta_locked(fs);
    bcache__flush_drive(fs->drive_);
    if (!fs->is_ro_forced_ && !(mount->flags_ & MNT_RDONLY) && !(fs->sb_.s_state_ & EXT4_VALID_FS))
    {
        fs->sb_.s_state_ |= EXT4_VALID_FS;
        fs->is_sb_dirty_ = true;
        ext4__flush_meta_locked(fs);
        bcache__flush_drive(fs->drive_);
    }
    spin_unlock_irqrestore(&fs->lock_, flags);
}
void ext4__invalidate_drive(int drive)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ext4_icache_lock__, &flags);
    for (int i = 0; i < EXT4_INCORE_MAX; i++)
    {
        if (ext4_icache__[i].fs_ && ext4_icache__[i].fs_->drive_ == drive)
        {
            ext4__pcache_inval_fs(ext4_icache__[i].fs_);
            if (ext4_icache__[i].refcount_ <= 0)
                ext4__icache_drop_locked__(&ext4_icache__[i]);
        }
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, flags);
}
static int ext4__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    if (!mount || !mount->fs_data_ || !path || !out_node)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    bool want_write = ((flags & 3) == O_WRONLY || (flags & 3) == O_RDWR || (flags & (O_CREAT | O_TRUNC)));
    if (want_write && (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY)))
        return -err_rofs;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    u32 parent_ino = EXT4_ROOT_INO;
    char last_comp[256];
    struct ext4_inode in;
    u8 raw_tail[EXT4_INODE_RAW_CAP];
    memset(raw_tail, 0, sizeof(raw_tail));
    bool is_excl = ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL));
    bool follow = ((flags & O_NOFOLLOW) == 0) && !is_excl;
    int rres = ext4__resolve_path(fs, path, follow, &ino, &in, &parent_ino, last_comp);
    if (rres == 0 && is_excl)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_exist;
    }
    if (rres == 0 && !follow && (in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFLNK)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_loop;
    }
    bool was_created = false;
    if (rres == -err_noent && (flags & O_CREAT))
    {
        if (!last_comp[0])
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_noent;
        }
        struct ext4_inode pin;
        if (ext4__read_inode(fs, parent_ino, &pin) != 0)
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_io;
        }
        if (!is_ext4_perm_ok(&pin, 3U) || is_ext4_write_blocked(pin.i_flags_, false))
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_acces;
        }
        u32 pref = (parent_ino - 1U) / fs->sb_.s_inodes_per_group_;
        ino = ext4__alloc_inode(fs, pref, false);
        if (!ino)
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_nospc;
        }
        u32 cmode = (flags & 0x20000000) ? (((u32)flags >> 20) & 0777U) : ((cur_task && cur_task->is_ring3_) ? (0666U & ~cur_task->umask_) : 0644U);
        ext4_init_new_inode(fs, &in, ino, (u16)(EXT4_S_IFREG | (cmode & 0777U)), true);
        in.i_links_count_ = 1U;
        if (ext4__write_inode_raw(fs, ino, &in, 0) != 0 ||
            ext4__dir_add_entry(fs, parent_ino, &pin, last_comp, ino, EXT4_FT_REG_FILE) != 0)
        {
            ext4__free_inode(fs, ino, false);
            spin_unlock_irqrestore(lk, ifl);
            return -err_io;
        }
        ext4__flush_meta_locked(fs);
        ext4__pcache_inval_prefix(fs, path);
        was_created = true;
        rres = 0;
    }
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    if (ext4__read_inode_raw(fs, ino, &in, raw_tail) != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    bool is_dir = (in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR;
    if ((flags & O_DIRECTORY) && !is_dir)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_notdir;
    }
    if (is_dir && want_write)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_isdir;
    }
    u32 acc = 0;
    if ((flags & 3) == O_RDONLY || (flags & 3) == O_RDWR)
        acc |= 4U;
    if ((flags & 3) == O_WRONLY || (flags & 3) == O_RDWR || (flags & O_TRUNC))
        acc |= 2U;
    if (!was_created && acc && !is_ext4_perm_ok(&in, acc))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_acces;
    }
    if ((flags & O_TRUNC) && !is_dir && is_ext4_write_blocked(in.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    struct ext4_incore_inode *ic = ext4__icache_acquire(fs, ino, &in, raw_tail);
    if (!ic)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_nomem;
    }
    if ((flags & O_TRUNC) && !is_dir)
    {
        if (!is_ext4_fast_symlink(&ic->inode_))
            ext4__inode_trunc_to(fs, ino, &ic->inode_, 0);
        if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && (ic->inode_.i_mode_ & 06000U))
            ic->inode_.i_mode_ &= (u16)~06000U;
        ext4__write_inode_raw(fs, ino, &ic->inode_, ic->raw_tail_);
        ext4__flush_meta_locked(fs);
        ic->is_dirty_ = false;
    }
    struct ext4_file_handle *fh = (struct ext4_file_handle *)malloc_kern(sizeof(struct ext4_file_handle));
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!fh || !node)
    {
        if (fh)
            mfree_kern(fh);
        if (node)
            mfree_kern(node);
        irq_flags_t icf;
        spin_lock_irqsave(&ext4_icache_lock__, &icf);
        if (ic->refcount_ > 0)
            ic->refcount_--;
        if (ic->refcount_ <= 0 && !ic->is_dirty_)
            ext4__icache_drop_locked__(ic);
        spin_unlock_irqrestore(&ext4_icache_lock__, icf);
        spin_unlock_irqrestore(lk, ifl);
        return -err_nomem;
    }
    memset(node, 0, sizeof(*node));
    fh->fs_ = fs;
    fh->ino_ = ino;
    fh->ic_ = ic;
    strncpy(node->name_, last_comp[0] ? last_comp : "/", sizeof(node->name_) - 1);
    node->flags_ = (u32)flags;
    node->size_ = ext4__inode_size(&ic->inode_);
    node->inode_ = ino;
    node->mode_ = ic->inode_.i_mode_;
    node->uid_ = ext4__inode_uid(&ic->inode_);
    node->gid_ = ext4__inode_gid(&ic->inode_);
    node->mtime_ = ic->inode_.i_mtime_;
    node->dev_ = (u32)fs->drive_;
    node->read_ = ext4__node_read;
    node->write_ = ext4__node_write;
    node->close_ = ext4__node_close;
    node->truncate_ = ext4__node_truncate;
    node->fchmod_ = ext4__node_fchmod;
    node->fchown_ = ext4__node_fchown;
    node->stat_ = ext4__node_stat;
    node->refcount_ = 1;
    node->mount_ = mount;
    node->ptr_ = fh;
    *out_node = node;
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    if (!mount || !mount->fs_data_ || !entries || max_entries <= 0)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, true, &ino, &in, 0, 0);
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    if ((in.i_mode_ & EXT4_S_IFMT) != EXT4_S_IFDIR)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_notdir;
    }
    if (!is_ext4_perm_ok(&in, 4U))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_acces;
    }
    u8 *blk = (u8 *)malloc_kern(fs->blk_sz_);
    if (!blk)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_nomem;
    }
    u32 num_blks = ext4__dir_num_blks(fs, &in);
    int cnt = 0;
    for (u32 b = 0; b < num_blks && cnt < max_entries; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, ino, &in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0)
            continue;
        if (fs->has_csum_ && !(in.i_flags_ & EXT4_FL_INDEX) &&
            !is_ext4_dir_blk_csum_ok(fs, ino, in.i_generation_, blk))
            continue;
        u32 off = 0;
        while (off + 8U <= fs->blk_sz_ && cnt < max_entries)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (de->inode_ != 0 && de->name_len_ > 0 && (u32)de->name_len_ + 8U <= (u32)de->rec_len_)
            {
                bool is_dot = (de->name_len_ == 1 && de->name_[0] == '.');
                bool is_dotdot = (de->name_len_ == 2 && de->name_[0] == '.' && de->name_[1] == '.');
                if (!is_dot && !is_dotdot)
                {
                    u8 nlen = (de->name_len_ < 255U) ? de->name_len_ : 254U;
                    memcpy(entries[cnt].name_, de->name_, nlen);
                    entries[cnt].name_[nlen] = '\0';
                    entries[cnt].is_dir_ = (de->file_type_ == EXT4_FT_DIR);
                    struct ext4_inode cin;
                    if (ext4__read_inode(fs, de->inode_, &cin) == 0)
                    {
                        entries[cnt].size_ = ext4_stat_size32(&cin);
                        entries[cnt].is_dir_ = ((cin.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR);
                    }
                    else
                    {
                        entries[cnt].size_ = 0;
                    }
                    cnt++;
                }
            }
            off += de->rec_len_;
        }
    }
    mfree_kern(blk);
    spin_unlock_irqrestore(lk, ifl);
    return cnt;
}
static int ext4__mkdir_mode(struct vfs_mount *mount, const char *path, u32 mode)
{
    if (!mount || !mount->fs_data_ || !path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 exist_ino = 0, parent_ino = EXT4_ROOT_INO;
    char name[256];
    struct ext4_inode tmp;
    int rres = ext4__resolve_path(fs, path, false, &exist_ino, &tmp, &parent_ino, name);
    if (rres == 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_exist;
    }
    if (rres != -err_noent || !name[0])
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    struct ext4_inode pin;
    if (ext4__read_inode(fs, parent_ino, &pin) != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    if (!is_ext4_perm_ok(&pin, 3U) || is_ext4_write_blocked(pin.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_acces;
    }
    u32 pref = (parent_ino - 1U) / fs->sb_.s_inodes_per_group_;
    u32 new_ino = ext4__alloc_inode(fs, pref, true);
    if (!new_ino)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_nospc;
    }
    struct ext4_inode nin;
    u32 um = (cur_task && cur_task->is_ring3_) ? (cur_task->umask_ & 0777U) : 022U;
    u32 dmode = (mode & 07777U) & ~um;
    ext4_init_new_inode(fs, &nin, new_ino, (u16)(EXT4_S_IFDIR | dmode), true);
    nin.i_links_count_ = 2U;
    u64 dir_pblk = 0;
    if (ext4__map_blk_alloc(fs, new_ino, &nin, 0, &dir_pblk) != 0 || dir_pblk == 0)
    {
        ext4__free_inode(fs, new_ino, true);
        spin_unlock_irqrestore(lk, ifl);
        return -err_nospc;
    }
    u8 *blk = (u8 *)malloc_kern(fs->blk_sz_);
    if (!blk)
    {
        ext4__trunc_blocks(fs, new_ino, &nin, 0);
        ext4__free_inode(fs, new_ino, true);
        spin_unlock_irqrestore(lk, ifl);
        return -err_nomem;
    }
    ext4__init_dir_block(fs, new_ino, nin.i_generation_, parent_ino, blk);
    int wrc = ext4__write_blk(fs, dir_pblk, blk);
    mfree_kern(blk);
    if (wrc != 0)
    {
        ext4__trunc_blocks(fs, new_ino, &nin, 0);
        ext4__free_inode(fs, new_ino, true);
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    ext4__inode_set_size(&nin, fs->blk_sz_);
    if (ext4__write_inode_raw(fs, new_ino, &nin, 0) != 0 ||
        ext4__dir_add_entry(fs, parent_ino, &pin, name, new_ino, EXT4_FT_DIR) != 0)
    {
        ext4__trunc_blocks(fs, new_ino, &nin, 0);
        ext4__free_inode(fs, new_ino, true);
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    if (pin.i_links_count_ != 1U || !(fs->sb_.s_feature_ro_compat_ & EXT4_RO_COMPAT_DIR_NLINK))
    {
        if (pin.i_links_count_ < 65000U)
            pin.i_links_count_++;
        else if (fs->sb_.s_feature_ro_compat_ & EXT4_RO_COMPAT_DIR_NLINK)
            pin.i_links_count_ = 1U;
        ext4__write_inode(fs, parent_ino, &pin);
    }
    ext4__flush_meta_locked(fs);
    ext4__pcache_inval_prefix(fs, path);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__mkdir(struct vfs_mount *mount, const char *path)
{
    return ext4__mkdir_mode(mount, path, 0755U);
}
static int ext4__unlink(struct vfs_mount *mount, const char *path)
{
    if (!mount || !mount->fs_data_ || !path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0, parent_ino = EXT4_ROOT_INO;
    char name[256];
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, false, &ino, &in, &parent_ino, name);
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    if (ino == EXT4_ROOT_INO || !name[0])
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_busy;
    }
    struct ext4_inode pin;
    if (ext4__read_inode(fs, parent_ino, &pin) != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    if (!is_ext4_perm_ok(&pin, 3U) || is_ext4_write_blocked(pin.i_flags_, false) ||
        is_ext4_write_blocked(in.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_acces;
    }
    if ((pin.i_mode_ & 01000U) && cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        cur_task->euid_ != (int)ext4__inode_uid(&pin) && cur_task->euid_ != (int)ext4__inode_uid(&in))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    bool is_dir = (in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR;
    if (is_dir && !is_ext4_dir_empty(fs, ino, &in))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_notempty;
    }
    if (ext4__dir_rm_entry(fs, parent_ino, &pin, name) != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    if (is_dir)
    {
        if (pin.i_links_count_ > 2U)
        {
            pin.i_links_count_--;
            ext4__write_inode(fs, parent_ino, &pin);
        }
        in.i_links_count_ = 0;
    }
    else if (in.i_links_count_ > 0)
    {
        in.i_links_count_--;
    }
    bool is_open = false;
    irq_flags_t icf;
    spin_lock_irqsave(&ext4_icache_lock__, &icf);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, ino);
    if (ic && ic->refcount_ > 0)
    {
        ic->inode_.i_links_count_ = in.i_links_count_;
        if (in.i_links_count_ == 0)
            ic->is_unlinked_ = true;
        is_open = true;
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, icf);
    if (in.i_links_count_ == 0 && !is_open)
    {
        if (!is_ext4_fast_symlink(&in))
            ext4__inode_trunc_to(fs, ino, &in, 0);
        in.i_dtime_ = vfs__fetch_unix_time();
        ext4__write_inode(fs, ino, &in);
        ext4__free_inode(fs, ino, is_dir);
    }
    else
    {
        in.i_ctime_ = vfs__fetch_unix_time();
        ext4__write_inode(fs, ino, &in);
    }
    ext4__flush_meta_locked(fs);
    ext4__pcache_inval_prefix(fs, path);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__rename(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    if (!mount || !mount->fs_data_ || !old_path || !new_path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 old_ino = 0, old_pino = EXT4_ROOT_INO;
    char old_name[256];
    struct ext4_inode old_in;
    int r1 = ext4__resolve_path(fs, old_path, false, &old_ino, &old_in, &old_pino, old_name);
    if (r1 != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return r1;
    }
    u32 new_ino = 0, new_pino = EXT4_ROOT_INO;
    char new_name[256];
    struct ext4_inode new_in;
    int r2 = ext4__resolve_path(fs, new_path, false, &new_ino, &new_in, &new_pino, new_name);
    if (r2 != 0 && r2 != -err_noent)
    {
        spin_unlock_irqrestore(lk, ifl);
        return r2;
    }
    if (!old_name[0])
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_busy;
    }
    if (!new_name[0])
    {
        spin_unlock_irqrestore(lk, ifl);
        return (r2 == -err_noent) ? -err_noent : -err_busy;
    }
    if (r2 == 0 && new_ino == old_ino)
    {
        spin_unlock_irqrestore(lk, ifl);
        return 0;
    }
    struct ext4_inode old_pin, new_pin;
    if (ext4__read_inode(fs, old_pino, &old_pin) != 0 || ext4__read_inode(fs, new_pino, &new_pin) != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    if (!is_ext4_perm_ok(&old_pin, 3U) || !is_ext4_perm_ok(&new_pin, 3U) ||
        is_ext4_write_blocked(old_pin.i_flags_, false) ||
        is_ext4_write_blocked(new_pin.i_flags_, false) ||
        is_ext4_write_blocked(old_in.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_acces;
    }
    if ((old_pin.i_mode_ & 01000U) && cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        cur_task->euid_ != (int)ext4__inode_uid(&old_pin) && cur_task->euid_ != (int)ext4__inode_uid(&old_in))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    bool is_old_dir = (old_in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR;
    if (is_old_dir)
    {
        if (old_ino == new_pino)
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_inval;
        }
        if (old_pino != new_pino)
        {
            u32 walk_ino = new_pino;
            for (int hops = 0; hops < 64 && walk_ino != EXT4_ROOT_INO; hops++)
            {
                if (walk_ino == old_ino)
                {
                    spin_unlock_irqrestore(lk, ifl);
                    return -err_inval;
                }
                struct ext4_inode walk_in;
                if (ext4__read_inode(fs, walk_ino, &walk_in) != 0)
                    break;
                u32 next_up = ext4__dir_lookup(fs, walk_ino, &walk_in, "..", 0);
                if (next_up == 0 || next_up == walk_ino)
                    break;
                walk_ino = next_up;
            }
        }
    }
    u8 ft = is_old_dir ? EXT4_FT_DIR : ((old_in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFLNK ? EXT4_FT_SYMLINK : EXT4_FT_REG_FILE);
    if (r2 == 0)
    {
        if (is_ext4_write_blocked(new_in.i_flags_, false))
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_perm;
        }
        if ((new_pin.i_mode_ & 01000U) && cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
            cur_task->euid_ != (int)ext4__inode_uid(&new_pin) && cur_task->euid_ != (int)ext4__inode_uid(&new_in))
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_perm;
        }
        bool is_new_dir = (new_in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR;
        if (is_old_dir != is_new_dir)
        {
            spin_unlock_irqrestore(lk, ifl);
            return is_new_dir ? -err_isdir : -err_notdir;
        }
        if (is_new_dir && !is_ext4_dir_empty(fs, new_ino, &new_in))
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_notempty;
        }
        if (ext4__dir_replace_entry(fs, new_pino, &new_pin, new_name, old_ino, ft) != 0)
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_io;
        }
        if (is_new_dir)
        {
            new_in.i_links_count_ = 0;
            if (old_pino == new_pino && new_pin.i_links_count_ > 2U)
            {
                new_pin.i_links_count_--;
                ext4__write_inode(fs, new_pino, &new_pin);
            }
        }
        else if (new_in.i_links_count_ > 0)
            new_in.i_links_count_--;
        bool is_open = false;
        irq_flags_t icf;
        spin_lock_irqsave(&ext4_icache_lock__, &icf);
        struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, new_ino);
        if (ic && ic->refcount_ > 0)
        {
            ic->inode_.i_links_count_ = new_in.i_links_count_;
            if (new_in.i_links_count_ == 0)
                ic->is_unlinked_ = true;
            is_open = true;
        }
        spin_unlock_irqrestore(&ext4_icache_lock__, icf);
        if (new_in.i_links_count_ == 0 && !is_open)
        {
            if (!is_ext4_fast_symlink(&new_in))
                ext4__inode_trunc_to(fs, new_ino, &new_in, 0);
            new_in.i_dtime_ = vfs__fetch_unix_time();
            ext4__write_inode(fs, new_ino, &new_in);
            ext4__free_inode(fs, new_ino, is_new_dir);
        }
        else
        {
            ext4__write_inode(fs, new_ino, &new_in);
        }
    }
    else
    {
        if (ext4__dir_add_entry(fs, new_pino, &new_pin, new_name, old_ino, ft) != 0)
        {
            spin_unlock_irqrestore(lk, ifl);
            return -err_io;
        }
        if (is_old_dir && new_pino != old_pino)
        {
            if (new_pin.i_links_count_ < 65000U && new_pin.i_links_count_ != 1U)
            {
                new_pin.i_links_count_++;
                ext4__write_inode(fs, new_pino, &new_pin);
            }
        }
    }
    if (old_pino == new_pino)
        ext4__read_inode(fs, old_pino, &old_pin);
    ext4__dir_rm_entry(fs, old_pino, &old_pin, old_name);
    if (is_old_dir && old_pino != new_pino)
    {
        ext4__dir_replace_entry(fs, old_ino, &old_in, "..", new_pino, EXT4_FT_DIR);
        if (old_pin.i_links_count_ > 2U)
        {
            old_pin.i_links_count_--;
            ext4__write_inode(fs, old_pino, &old_pin);
        }
    }
    ext4__flush_meta_locked(fs);
    ext4__pcache_inval_prefix(fs, old_path);
    ext4__pcache_inval_prefix(fs, new_path);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__stat_common(struct vfs_mount *mount, const char *path, bool follow, struct stat *out_st)
{
    if (!mount || !mount->fs_data_ || !path || !out_st)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, follow, &ino, &in, 0, 0);
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    irq_flags_t icf;
    spin_lock_irqsave(&ext4_icache_lock__, &icf);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, ino);
    if (ic)
        in = ic->inode_;
    spin_unlock_irqrestore(&ext4_icache_lock__, icf);
    out_st->size_ = ext4__inode_size(&in);
    out_st->is_dir_ = ((in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR) ? 1 : 0;
    out_st->mode_ = in.i_mode_;
    out_st->uid_ = ext4__inode_uid(&in);
    out_st->gid_ = ext4__inode_gid(&in);
    out_st->mtime_ = in.i_mtime_;
    out_st->st_dev_ = (u32)fs->drive_;
    out_st->st_ino_ = ino;
    out_st->st_nlink_ = in.i_links_count_;
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    return ext4__stat_common(mount, path, true, out_st);
}
static int ext4__lstat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    return ext4__stat_common(mount, path, false, out_st);
}
static int ext4__chmod(struct vfs_mount *mount, const char *path, u32 mode)
{
    if (!mount || !mount->fs_data_ || !path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, true, &ino, &in, 0, 0);
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && cur_task->euid_ != (int)ext4__inode_uid(&in))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    if (in.i_flags_ & (EXT4_FL_IMMUTABLE | EXT4_FL_APPEND))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    u32 clean = mode & 07777U;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && cur_task->egid_ != (int)ext4__inode_gid(&in))
        clean &= ~02000U;
    in.i_mode_ = (u16)((in.i_mode_ & EXT4_S_IFMT) | clean);
    in.i_ctime_ = vfs__fetch_unix_time();
    ext4__write_inode(fs, ino, &in);
    irq_flags_t icf;
    spin_lock_irqsave(&ext4_icache_lock__, &icf);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, ino);
    if (ic)
    {
        ic->inode_.i_mode_ = in.i_mode_;
        ic->inode_.i_ctime_ = in.i_ctime_;
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, icf);
    if ((in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR)
        ext4__pcache_inval_prefix(fs, path);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__chown(struct vfs_mount *mount, const char *path, u32 uid, u32 gid)
{
    if (!mount || !mount->fs_data_ || !path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        return -err_perm;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, true, &ino, &in, 0, 0);
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    if (in.i_flags_ & (EXT4_FL_IMMUTABLE | EXT4_FL_APPEND))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    if (uid != (u32)-1)
        ext4__inode_set_uid(&in, uid);
    if (gid != (u32)-1)
        ext4__inode_set_gid(&in, gid);
    in.i_mode_ &= (u16)~06000U;
    in.i_ctime_ = vfs__fetch_unix_time();
    ext4__write_inode(fs, ino, &in);
    irq_flags_t icf;
    spin_lock_irqsave(&ext4_icache_lock__, &icf);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, ino);
    if (ic)
    {
        ic->inode_.i_uid_ = in.i_uid_;
        ic->inode_.i_uid_high_ = in.i_uid_high_;
        ic->inode_.i_gid_ = in.i_gid_;
        ic->inode_.i_gid_high_ = in.i_gid_high_;
        ic->inode_.i_mode_ = in.i_mode_;
        ic->inode_.i_ctime_ = in.i_ctime_;
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, icf);
    if ((in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR)
        ext4__pcache_inval_prefix(fs, path);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__get_flags(struct vfs_mount *mount, const char *path, u32 *out_flags)
{
    if (!mount || !mount->fs_data_ || !path || !out_flags)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, true, &ino, &in, 0, 0);
    spin_unlock_irqrestore(lk, ifl);
    if (rres != 0)
        return rres;
    *out_flags = in.i_flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_NODUMP);
    return 0;
}
static int ext4__set_flags(struct vfs_mount *mount, const char *path, u32 new_flags)
{
    if (!mount || !mount->fs_data_ || !path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        return -err_perm;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, true, &ino, &in, 0, 0);
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    u32 mask = TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_NODUMP;
    in.i_flags_ = (in.i_flags_ & ~mask) | (new_flags & mask);
    in.i_ctime_ = vfs__fetch_unix_time();
    ext4__write_inode(fs, ino, &in);
    irq_flags_t icf;
    spin_lock_irqsave(&ext4_icache_lock__, &icf);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, ino);
    if (ic)
    {
        ic->inode_.i_flags_ = in.i_flags_;
        ic->inode_.i_ctime_ = in.i_ctime_;
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, icf);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__utime(struct vfs_mount *mount, const char *path, u32 atime, u32 mtime)
{
    if (!mount || !mount->fs_data_ || !path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, true, &ino, &in, 0, 0);
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    if (is_ext4_write_blocked(in.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        cur_task->euid_ != (int)ext4__inode_uid(&in) &&
        !(atime == 0 && mtime == 0 && is_ext4_perm_ok(&in, 2U)))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    u32 now = vfs__fetch_unix_time();
    in.i_atime_ = atime ? atime : now;
    in.i_mtime_ = mtime ? mtime : now;
    in.i_ctime_ = now;
    ext4__write_inode(fs, ino, &in);
    irq_flags_t icf;
    spin_lock_irqsave(&ext4_icache_lock__, &icf);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, ino);
    if (ic)
    {
        ic->inode_.i_atime_ = in.i_atime_;
        ic->inode_.i_mtime_ = in.i_mtime_;
        ic->inode_.i_ctime_ = in.i_ctime_;
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, icf);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__link(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    if (!mount || !mount->fs_data_ || !old_path || !new_path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 target_ino = 0;
    struct ext4_inode tin;
    int r1 = ext4__resolve_path(fs, old_path, false, &target_ino, &tin, 0, 0);
    if (r1 != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return r1;
    }
    if ((tin.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR || is_ext4_write_blocked(tin.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_perm;
    }
    if (tin.i_links_count_ >= 65000U)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_mlink;
    }
    u32 exist_ino = 0, parent_ino = EXT4_ROOT_INO;
    char name[256];
    struct ext4_inode tmp;
    int r2 = ext4__resolve_path(fs, new_path, false, &exist_ino, &tmp, &parent_ino, name);
    if (r2 == 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_exist;
    }
    if (r2 != -err_noent || !name[0])
    {
        spin_unlock_irqrestore(lk, ifl);
        return r2;
    }
    struct ext4_inode pin;
    if (ext4__read_inode(fs, parent_ino, &pin) != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    if (!is_ext4_perm_ok(&pin, 3U) || is_ext4_write_blocked(pin.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_acces;
    }
    u8 ft = ((tin.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFLNK) ? EXT4_FT_SYMLINK : EXT4_FT_REG_FILE;
    if (ext4__dir_add_entry(fs, parent_ino, &pin, name, target_ino, ft) != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    tin.i_links_count_++;
    tin.i_ctime_ = vfs__fetch_unix_time();
    ext4__write_inode(fs, target_ino, &tin);
    irq_flags_t icf;
    spin_lock_irqsave(&ext4_icache_lock__, &icf);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, target_ino);
    if (ic)
    {
        ic->inode_.i_links_count_ = tin.i_links_count_;
        ic->inode_.i_ctime_ = tin.i_ctime_;
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, icf);
    ext4__flush_meta_locked(fs);
    ext4__pcache_inval_prefix(fs, new_path);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__symlink(struct vfs_mount *mount, const char *target, const char *link_path)
{
    if (!mount || !mount->fs_data_ || !target || !link_path)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    if (fs->is_ro_forced_ || (mount->flags_ & MNT_RDONLY))
        return -err_rofs;
    usize tlen = strlen(target);
    if (tlen == 0)
        return -err_noent;
    if (tlen >= 256U)
        return -err_nametoolong;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 exist_ino = 0, parent_ino = EXT4_ROOT_INO;
    char name[256];
    struct ext4_inode tmp;
    int rres = ext4__resolve_path(fs, link_path, false, &exist_ino, &tmp, &parent_ino, name);
    if (rres == 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_exist;
    }
    if (rres != -err_noent || !name[0])
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    struct ext4_inode pin;
    if (ext4__read_inode(fs, parent_ino, &pin) != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    if (!is_ext4_perm_ok(&pin, 3U) || is_ext4_write_blocked(pin.i_flags_, false))
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_acces;
    }
    u32 pref = (parent_ino - 1U) / fs->sb_.s_inodes_per_group_;
    u32 new_ino = ext4__alloc_inode(fs, pref, false);
    if (!new_ino)
    {
        spin_unlock_irqrestore(lk, ifl);
        return -err_nospc;
    }
    struct ext4_inode nin;
    bool is_fast = (tlen <= 60U);
    ext4_init_new_inode(fs, &nin, new_ino, (u16)(EXT4_S_IFLNK | 0777U), !is_fast);
    nin.i_links_count_ = 1U;
    if (is_fast)
    {
        memcpy((u8 *)nin.i_block_, target, tlen);
        ext4__inode_set_size(&nin, (u64)tlen);
    }
    else
    {
        if (ext4__inode_write_data(fs, new_ino, &nin, 0, (u32)tlen, (const u8 *)target) != (int)tlen)
        {
            ext4__trunc_blocks(fs, new_ino, &nin, 0);
            ext4__free_inode(fs, new_ino, false);
            spin_unlock_irqrestore(lk, ifl);
            return -err_nospc;
        }
    }
    if (ext4__write_inode_raw(fs, new_ino, &nin, 0) != 0 ||
        ext4__dir_add_entry(fs, parent_ino, &pin, name, new_ino, EXT4_FT_SYMLINK) != 0)
    {
        if (!is_fast)
            ext4__trunc_blocks(fs, new_ino, &nin, 0);
        ext4__free_inode(fs, new_ino, false);
        spin_unlock_irqrestore(lk, ifl);
        return -err_io;
    }
    ext4__flush_meta_locked(fs);
    ext4__pcache_inval_prefix(fs, link_path);
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
static int ext4__readlink(struct vfs_mount *mount, const char *path, char *out_buf, int max_len)
{
    if (!mount || !mount->fs_data_ || !path || !out_buf || max_len <= 0)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    u32 ino = 0;
    struct ext4_inode in;
    int rres = ext4__resolve_path(fs, path, false, &ino, &in, 0, 0);
    if (rres != 0)
    {
        spin_unlock_irqrestore(lk, ifl);
        return rres;
    }
    int len = ext4__readlink_inode(fs, ino, &in, out_buf, max_len);
    spin_unlock_irqrestore(lk, ifl);
    return len;
}
static int ext4__statvfs(struct vfs_mount *mount, u64 *out_bsize, u64 *out_blocks, u64 *out_bfree, u64 *out_bavail, u64 *out_files, u64 *out_ffree)
{
    if (!mount || !mount->fs_data_)
        return -err_inval;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    smp_spinlock_t *lk = ext4_mnt_lock(mount);
    irq_flags_t ifl;
    spin_lock_irqsave(lk, &ifl);
    if (out_bsize)
        *out_bsize = fs->blk_sz_;
    if (out_blocks)
        *out_blocks = fs->blocks_count_;
    if (out_bfree)
        *out_bfree = fs->free_blocks_count_;
    if (out_bavail)
        *out_bavail = fs->free_blocks_count_;
    if (out_files)
        *out_files = fs->sb_.s_inodes_count_;
    if (out_ffree)
        *out_ffree = fs->sb_.s_free_inodes_count_;
    spin_unlock_irqrestore(lk, ifl);
    return 0;
}
struct vfs_fs_ops ext4_fs_ops__ = {
    .name_ = "ext4",
    .mount_ = ext4__mount,
    .unmount_ = ext4__unmount,
    .sync_ = ext4__sync,
    .open_node_ = ext4__open_node,
    .readdir_ = ext4__readdir,
    .mkdir_ = ext4__mkdir,
    .mkdir_mode_ = ext4__mkdir_mode,
    .unlink_ = ext4__unlink,
    .rename_ = ext4__rename,
    .stat_ = ext4__stat,
    .chmod_ = ext4__chmod,
    .chown_ = ext4__chown,
    .get_flags_ = ext4__get_flags,
    .set_flags_ = ext4__set_flags,
    .utime_ = ext4__utime,
    .link_ = ext4__link,
    .symlink_ = ext4__symlink,
    .readlink_ = ext4__readlink,
    .lstat_ = ext4__lstat,
    .statvfs_ = ext4__statvfs,
};

// end