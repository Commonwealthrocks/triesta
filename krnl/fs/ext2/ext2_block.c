// ext2_block.c
// last updated: 26/12/2026
#include "ext2_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "mm/heap.h"
struct ext2_incore_inode *ext2_icache__ = 0;
smp_spinlock_t ext2_icache_lock__ = SMP_SPINLOCK_INIT;
u32 ext2__fetch_unix_time(void)
{
    return vfs__fetch_unix_time();
}
#define EXT2_ICACHE_BUCKETS 2048
static i16 icache_buckets__[EXT2_ICACHE_BUCKETS];
static i16 icache_free_head__ = -1;
static bool is_icache_init__ = false;
static inline u32 ext2__icache_hash(struct ext2_fs_info *fs, u32 ino)
{
    u32 h = (u32)((u64)fs >> 4) ^ (ino * 0x9E3779B9U);
    return h & (EXT2_ICACHE_BUCKETS - 1U);
}
// locked: caller holds ext2_icache_lock__ ->
static bool ext2__icache_init_locked__(void)
{
    if (is_icache_init__)
        return true;
    if (!ext2_icache__)
    {
        ext2_icache__ = (struct ext2_incore_inode *)malloc_kern(sizeof(struct ext2_incore_inode) * (usize)EXT2_INCORE_MAX);
        if (!ext2_icache__)
            return false;
        memset(ext2_icache__, 0, sizeof(struct ext2_incore_inode) * (usize)EXT2_INCORE_MAX);
    }
    for (int i = 0; i < EXT2_ICACHE_BUCKETS; i++)
        icache_buckets__[i] = -1;
    for (int i = 0; i < EXT2_INCORE_MAX; i++)
    {
        ext2_icache__[i].is_used_ = false;
        ext2_icache__[i].hash_next_ = (i + 1 < EXT2_INCORE_MAX) ? (i16)(i + 1) : -1;
    }
    icache_free_head__ = 0;
    is_icache_init__ = true;
    return true;
}
void ext2__icache_drop_locked__(struct ext2_incore_inode *ic)
{
    if (!ic || !ic->is_used_ || !ext2_icache__)
        return;
    i16 idx = (i16)(ic - &ext2_icache__[0]);
    if (idx < 0 || idx >= EXT2_INCORE_MAX)
        return;
    u32 b = ext2__icache_hash(ic->fs_, ic->ino_);
    i16 *pp = &icache_buckets__[b];
    while (*pp >= 0)
    {
        if (*pp == idx)
        {
            *pp = ic->hash_next_;
            break;
        }
        pp = &ext2_icache__[*pp].hash_next_;
    }
    ic->is_used_ = false;
    ic->hash_next_ = icache_free_head__;
    icache_free_head__ = idx;
}
struct ext2_incore_inode *ext2__find_incore__(struct ext2_fs_info *fs, u32 ino)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ext2_icache_lock__, &flags);
    if (!is_icache_init__)
    {
        spin_unlock_irqrestore(&ext2_icache_lock__, flags);
        return 0;
    }
    u32 b = ext2__icache_hash(fs, ino);
    for (i16 idx = icache_buckets__[b]; idx >= 0; idx = ext2_icache__[idx].hash_next_)
    {
        if (ext2_icache__[idx].is_used_ && ext2_icache__[idx].fs_ == fs && ext2_icache__[idx].ino_ == ino)
        {
            struct ext2_incore_inode *hit = &ext2_icache__[idx];
            spin_unlock_irqrestore(&ext2_icache_lock__, flags);
            return hit;
        }
    }
    spin_unlock_irqrestore(&ext2_icache_lock__, flags);
    return 0;
}
struct ext2_incore_inode *ext2__iget__(struct ext2_fs_info *fs, u32 ino, const struct ext2_inode *init_inode)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ext2_icache_lock__, &flags);
    if (!ext2__icache_init_locked__())
    {
        spin_unlock_irqrestore(&ext2_icache_lock__, flags);
        return 0;
    }
    u32 b = ext2__icache_hash(fs, ino);
    for (i16 idx = icache_buckets__[b]; idx >= 0; idx = ext2_icache__[idx].hash_next_)
    {
        if (ext2_icache__[idx].is_used_ && ext2_icache__[idx].fs_ == fs && ext2_icache__[idx].ino_ == ino)
        {
            ext2_icache__[idx].refcount_++;
            struct ext2_incore_inode *hit = &ext2_icache__[idx];
            spin_unlock_irqrestore(&ext2_icache_lock__, flags);
            return hit;
        }
    }
    if (icache_free_head__ < 0)
    {
        spin_unlock_irqrestore(&ext2_icache_lock__, flags);
        return 0;
    }
    i16 slot_idx = icache_free_head__;
    struct ext2_incore_inode *slot = &ext2_icache__[slot_idx];
    icache_free_head__ = slot->hash_next_;
    slot->is_used_ = true;
    slot->fs_ = fs;
    slot->ino_ = ino;
    slot->inode_ = *init_inode;
    slot->refcount_ = 1;
    slot->is_dirty_ = false;
    slot->is_unlinked_ = false;
    slot->hash_next_ = icache_buckets__[b];
    icache_buckets__[b] = slot_idx;
    spin_unlock_irqrestore(&ext2_icache_lock__, flags);
    return slot;
}
int ext2__read_blk(struct ext2_fs_info *fs, u32 blk_num, u8 *out_buf)
{
    if (blk_num == 0)
    {
        memset(out_buf, 0, fs->blk_sz_);
        return 0;
    }
    if (blk_num >= fs->sb_.s_blocks_count_)
        return -err_io;
    u64 lba = (u64)blk_num * (u64)fs->sects_per_blk_;
    return bcache__read_sects(fs->drive_, lba, (u8)fs->sects_per_blk_, out_buf);
}
int ext2__write_blk(struct ext2_fs_info *fs, u32 blk_num, const u8 *buf)
{
    if (blk_num == 0 || blk_num >= fs->sb_.s_blocks_count_)
        return -err_inval;
    u64 lba = (u64)blk_num * (u64)fs->sects_per_blk_;
    return bcache__write_sects(fs->drive_, lba, (u8)fs->sects_per_blk_, buf);
}
static void ext2__mark_meta_dirty(struct ext2_fs_info *fs, u32 group)
{
    fs->is_sb_dirty_ = true;
    u32 bgd_blk_idx = (group * (u32)sizeof(struct ext2_bgd)) / fs->blk_sz_;
    if (fs->bgd_dirty_ && bgd_blk_idx < fs->bgd_blocks_cnt_)
        fs->bgd_dirty_[bgd_blk_idx] = 1;
}
void ext2__flush_meta_locked(struct ext2_fs_info *fs)
{
    if (!fs)
        return;
    if (fs->is_sb_dirty_)
    {
        u8 sb_buf[1024];
        memset(sb_buf, 0, 1024);
        memcpy(sb_buf, &fs->sb_, sizeof(struct ext2_superblock));
        bcache__write_sects(fs->drive_, 2, 2, sb_buf);
        fs->is_sb_dirty_ = false;
    }
    if (!fs->bgd_ || !fs->bgd_dirty_)
        return;
    u32 bgd_block = (fs->blk_sz_ == 1024) ? 2 : 1;
    u8 *bgd_ptr = (u8 *)fs->bgd_;
    for (u32 b = 0; b < fs->bgd_blocks_cnt_; b++)
    {
        if (fs->bgd_dirty_[b])
        {
            ext2__write_blk(fs, bgd_block + b, bgd_ptr + (b * fs->blk_sz_));
            fs->bgd_dirty_[b] = 0;
        }
    }
}
int ext2__read_inode(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *out_inode)
{
    if (!fs || fs->sb_.s_inodes_per_group_ == 0 || ino < 1 || ino > fs->sb_.s_inodes_count_)
        return -err_inval;
    struct ext2_incore_inode *ic = ext2__find_incore__(fs, ino);
    if (ic)
    {
        *out_inode = ic->inode_;
        return 0;
    }
    u32 group = (ino - 1) / fs->sb_.s_inodes_per_group_;
    u32 index = (ino - 1) % fs->sb_.s_inodes_per_group_;
    if (group >= fs->num_groups_)
        return -err_inval;
    u64 byte_off = (u64)index * (u64)fs->inode_sz_;
    u64 table_blk64 = (u64)fs->bgd_[group].bg_inode_table_ + (byte_off / (u64)fs->blk_sz_);
    if (table_blk64 == 0 || table_blk64 >= (u64)fs->sb_.s_blocks_count_)
        return -err_inval;
    u32 table_blk = (u32)table_blk64;
    u32 off = (u32)(byte_off % (u64)fs->blk_sz_);
    if (off + sizeof(struct ext2_inode) > fs->blk_sz_)
        return -err_inval;
    u64 lba = (u64)table_blk * (u64)fs->sects_per_blk_;
    if (bcache__read_bytes(fs->drive_, lba, off, sizeof(struct ext2_inode), (u8 *)out_inode) != 0)
        return -err_io;
    return 0;
}
int ext2__write_inode(struct ext2_fs_info *fs, u32 ino, const struct ext2_inode *in_inode)
{
    if (!fs || fs->sb_.s_inodes_per_group_ == 0 || ino < 1 || ino > fs->sb_.s_inodes_count_)
        return -err_inval;
    u32 group = (ino - 1) / fs->sb_.s_inodes_per_group_;
    u32 index = (ino - 1) % fs->sb_.s_inodes_per_group_;
    if (group >= fs->num_groups_)
        return -err_inval;
    u64 byte_off = (u64)index * (u64)fs->inode_sz_;
    u64 table_blk64 = (u64)fs->bgd_[group].bg_inode_table_ + (byte_off / (u64)fs->blk_sz_);
    if (table_blk64 == 0 || table_blk64 >= (u64)fs->sb_.s_blocks_count_)
        return -err_inval;
    u32 table_blk = (u32)table_blk64;
    u32 off = (u32)(byte_off % (u64)fs->blk_sz_);
    if (off + sizeof(struct ext2_inode) > fs->blk_sz_)
        return -err_inval;
    u64 lba = (u64)table_blk * (u64)fs->sects_per_blk_;
    if (bcache__write_bytes(fs->drive_, lba, off, sizeof(struct ext2_inode), (const u8 *)in_inode) != 0)
        return -err_io;
    return 0;
}
u32 ext2__fetch_blk_lba(struct ext2_fs_info *fs, struct ext2_inode *inode, u32 blk_idx)
{
    if (blk_idx < 12)
        return inode->i_block_[blk_idx];
    u32 ptrs_per_blk = fs->blk_sz_ / 4;
    blk_idx -= 12;
    if (blk_idx < ptrs_per_blk)
    {
        if (inode->i_block_[12] == 0)
            return 0;
        bool is_ind_heap = (fs->ind_scratch_ == 0);
        u32 *ind_buf = is_ind_heap ? (u32 *)malloc_kern(fs->blk_sz_) : (u32 *)fs->ind_scratch_;
        if (!ind_buf)
            return 0;
        if (ext2__read_blk(fs, inode->i_block_[12], (u8 *)ind_buf) != 0)
        {
            if (is_ind_heap)
                mfree_kern(ind_buf);
            return 0;
        }
        u32 phys_blk = ind_buf[blk_idx];
        if (is_ind_heap)
            mfree_kern(ind_buf);
        return phys_blk;
    }
    blk_idx -= ptrs_per_blk;
    if (blk_idx < ptrs_per_blk * ptrs_per_blk)
    {
        if (inode->i_block_[13] == 0)
            return 0;
        u32 dbl_ind1 = blk_idx / ptrs_per_blk;
        u32 dbl_ind2 = blk_idx % ptrs_per_blk;
        bool is_ind_heap = (fs->ind_scratch_ == 0);
        u32 *ind_buf = is_ind_heap ? (u32 *)malloc_kern(fs->blk_sz_) : (u32 *)fs->ind_scratch_;
        if (!ind_buf)
            return 0;
        if (ext2__read_blk(fs, inode->i_block_[13], (u8 *)ind_buf) != 0)
        {
            if (is_ind_heap)
                mfree_kern(ind_buf);
            return 0;
        }
        u32 sec_lvl_blk = ind_buf[dbl_ind1];
        if (sec_lvl_blk == 0 || ext2__read_blk(fs, sec_lvl_blk, (u8 *)ind_buf) != 0)
        {
            if (is_ind_heap)
                mfree_kern(ind_buf);
            return 0;
        }
        u32 phys_blk = ind_buf[dbl_ind2];
        if (is_ind_heap)
            mfree_kern(ind_buf);
        return phys_blk;
    }
    return 0;
}
static u32 ext2__alloc_blk_run(struct ext2_fs_info *fs, u32 max_blks, bool should_zero, u32 *out_cnt)
{
    if (out_cnt)
        *out_cnt = 0;
    if (max_blks == 0)
        max_blks = 1;
    bool is_bmp_heap = (fs->bmp_scratch_ == 0);
    u8 *bitmap = is_bmp_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->bmp_scratch_;
    if (!bitmap)
        return 0;
    u32 start_g = (fs->num_groups_ > 0) ? (fs->last_alloc_grp_ % fs->num_groups_) : 0;
    for (u32 step = 0; step < fs->num_groups_; step++)
    {
        u32 g = (start_g + step) % fs->num_groups_;
        if (fs->bgd_[g].bg_free_blocks_count_ == 0)
            continue;
        if (ext2__read_blk(fs, fs->bgd_[g].bg_block_bitmap_, bitmap) != 0)
            continue;
        u64 grp_start = (u64)g * (u64)fs->sb_.s_blocks_per_group_ + (u64)fs->sb_.s_first_data_block_;
        if (grp_start >= (u64)fs->sb_.s_blocks_count_)
            continue;
        u32 blocks_in_grp = fs->sb_.s_blocks_per_group_;
        u64 rem_blks = (u64)fs->sb_.s_blocks_count_ - grp_start;
        if (rem_blks < (u64)blocks_in_grp)
            blocks_in_grp = (u32)rem_blks;
        if (blocks_in_grp > fs->blk_sz_ * 8U)
            blocks_in_grp = fs->blk_sz_ * 8U;
        u32 words = blocks_in_grp / 64U;
        const u64 *wmap = (const u64 *)bitmap;
        u32 hit = blocks_in_grp;
        for (u32 w = 0; w < words; w++)
        {
            if (wmap[w] != ~0ULL)
            {
                hit = w * 64U + (u32)__builtin_ctzll(~wmap[w]);
                break;
            }
        }
        if (hit >= blocks_in_grp)
        {
            for (u32 i = words * 64U; i < blocks_in_grp; i++)
            {
                if (!(bitmap[i / 8U] & (1U << (i % 8U))))
                {
                    hit = i;
                    break;
                }
            }
        }
        if (hit < blocks_in_grp)
        {
            u32 cap = max_blks;
            if (cap > fs->bgd_[g].bg_free_blocks_count_)
                cap = fs->bgd_[g].bg_free_blocks_count_;
            if (cap > blocks_in_grp - hit)
                cap = blocks_in_grp - hit;
            u32 run = 0;
            while (run < cap)
            {
                u32 idx = hit + run;
                if (bitmap[idx / 8U] & (1U << (idx % 8U)))
                    break;
                bitmap[idx / 8U] |= (u8)(1U << (idx % 8U));
                run++;
            }
            if (run == 0)
                continue;
            ext2__write_blk(fs, fs->bgd_[g].bg_block_bitmap_, bitmap);
            fs->bgd_[g].bg_free_blocks_count_ = (u16)(fs->bgd_[g].bg_free_blocks_count_ - run);
            fs->sb_.s_free_blocks_count_ -= run;
            fs->last_alloc_grp_ = g;
            ext2__mark_meta_dirty(fs, g);
            u32 phys_blk = g * fs->sb_.s_blocks_per_group_ + hit + fs->sb_.s_first_data_block_;
            if (should_zero)
            {
                memset(bitmap, 0, fs->blk_sz_);
                for (u32 r = 0; r < run; r++)
                    ext2__write_blk(fs, phys_blk + r, bitmap);
            }
            if (is_bmp_heap)
                mfree_kern(bitmap);
            if (out_cnt)
                *out_cnt = run;
            return phys_blk;
        }
    }
    if (is_bmp_heap)
        mfree_kern(bitmap);
    return 0;
}
u32 ext2__alloc_blk_ex(struct ext2_fs_info *fs, bool should_zero)
{
    u32 got = 0;
    return ext2__alloc_blk_run(fs, 1U, should_zero, &got);
}
u32 ext2__alloc_blk(struct ext2_fs_info *fs)
{
    return ext2__alloc_blk_ex(fs, true);
}
void ext2__free_blk(struct ext2_fs_info *fs, u32 blk_num)
{
    if (blk_num < fs->sb_.s_first_data_block_ || blk_num >= fs->sb_.s_blocks_count_)
        return;
    u32 adj = blk_num - fs->sb_.s_first_data_block_;
    u32 g = adj / fs->sb_.s_blocks_per_group_;
    u32 i = adj % fs->sb_.s_blocks_per_group_;
    if (g >= fs->num_groups_)
        return;
    bool is_bmp_heap = (fs->bmp_scratch_ == 0);
    u8 *bitmap = is_bmp_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->bmp_scratch_;
    if (!bitmap)
        return;
    if (ext2__read_blk(fs, fs->bgd_[g].bg_block_bitmap_, bitmap) == 0 &&
        (bitmap[i / 8] & (1U << (i % 8))))
    {
        bitmap[i / 8] &= (u8) ~(1U << (i % 8));
        if (ext2__write_blk(fs, fs->bgd_[g].bg_block_bitmap_, bitmap) == 0)
        {
            fs->bgd_[g].bg_free_blocks_count_++;
            fs->sb_.s_free_blocks_count_++;
            ext2__mark_meta_dirty(fs, g);
        }
    }
    if (is_bmp_heap)
        mfree_kern(bitmap);
}
u32 ext2__alloc_inode(struct ext2_fs_info *fs, bool is_dir)
{
    bool is_bmp_heap = (fs->bmp_scratch_ == 0);
    u8 *bitmap = is_bmp_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->bmp_scratch_;
    if (!bitmap)
        return 0;
    for (u32 g = 0; g < fs->num_groups_; g++)
    {
        if (fs->bgd_[g].bg_free_inodes_count_ == 0)
            continue;
        if (ext2__read_blk(fs, fs->bgd_[g].bg_inode_bitmap_, bitmap) != 0)
            continue;
        u32 inodes_in_grp = fs->sb_.s_inodes_per_group_;
        u32 start_idx = 0;
        if (g == 0)
        {
            u32 fi = (fs->sb_.s_rev_level_ >= 1 && fs->sb_.s_first_ino_ >= 11U) ? fs->sb_.s_first_ino_ : 11U;
            start_idx = fi - 1U;
        }
        for (u32 i = start_idx; i < inodes_in_grp; i++)
        {
            u32 ino = g * fs->sb_.s_inodes_per_group_ + i + 1;
            if (ino == 0 || ino > fs->sb_.s_inodes_count_)
                continue;
            u32 byte_idx = i / 8;
            u32 bit_idx = i % 8;
            if (!(bitmap[byte_idx] & (1U << bit_idx)))
            {
                bitmap[byte_idx] |= (u8)(1U << bit_idx);
                ext2__write_blk(fs, fs->bgd_[g].bg_inode_bitmap_, bitmap);
                fs->bgd_[g].bg_free_inodes_count_--;
                if (is_dir)
                    fs->bgd_[g].bg_used_dirs_count_++;
                fs->sb_.s_free_inodes_count_--;
                ext2__mark_meta_dirty(fs, g);
                if (is_bmp_heap)
                    mfree_kern(bitmap);
                return ino;
            }
        }
    }
    if (is_bmp_heap)
        mfree_kern(bitmap);
    return 0;
}
void ext2__free_inode(struct ext2_fs_info *fs, u32 ino, bool is_dir)
{
    if (ino < 1 || ino > fs->sb_.s_inodes_count_)
        return;
    u32 g = (ino - 1) / fs->sb_.s_inodes_per_group_;
    u32 i = (ino - 1) % fs->sb_.s_inodes_per_group_;
    if (g >= fs->num_groups_)
        return;
    bool is_bmp_heap = (fs->bmp_scratch_ == 0);
    u8 *bitmap = is_bmp_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->bmp_scratch_;
    if (!bitmap)
        return;
    if (ext2__read_blk(fs, fs->bgd_[g].bg_inode_bitmap_, bitmap) == 0 &&
        (bitmap[i / 8] & (1U << (i % 8))))
    {
        bitmap[i / 8] &= (u8) ~(1U << (i % 8));
        if (ext2__write_blk(fs, fs->bgd_[g].bg_inode_bitmap_, bitmap) == 0)
        {
            fs->bgd_[g].bg_free_inodes_count_++;
            if (is_dir && fs->bgd_[g].bg_used_dirs_count_ > 0)
                fs->bgd_[g].bg_used_dirs_count_--;
            fs->sb_.s_free_inodes_count_++;
            ext2__mark_meta_dirty(fs, g);
        }
    }
    if (is_bmp_heap)
        mfree_kern(bitmap);
}
static void ext2__free_indir_tree(struct ext2_fs_info *fs, u32 blk, int level, u32 *io_freed)
{
    if (blk == 0 || level <= 0)
        return;
    u32 *buf = (u32 *)malloc_kern(fs->blk_sz_);
    if (buf)
    {
        if (ext2__read_blk(fs, blk, (u8 *)buf) == 0)
        {
            u32 ppb = fs->blk_sz_ / 4U;
            for (u32 i = 0; i < ppb; i++)
            {
                if (buf[i] == 0)
                    continue;
                if (level == 1)
                {
                    ext2__free_blk(fs, buf[i]);
                    if (io_freed)
                        (*io_freed)++;
                }
                else
                {
                    ext2__free_indir_tree(fs, buf[i], level - 1, io_freed);
                }
            }
        }
        mfree_kern(buf);
    }
    ext2__free_blk(fs, blk);
    if (io_freed)
        (*io_freed)++;
}
void ext2__inode_trunc(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode)
{
    if (inode->i_blocks_ == 0 ||
        ((inode->i_mode_ & EXT2_S_IFMT) == EXT2_S_IFLNK && inode->i_size_ <= sizeof(inode->i_block_)))
    {
        memset(inode->i_block_, 0, sizeof(inode->i_block_));
        inode->i_size_ = 0;
        inode->i_blocks_ = 0;
        ext2__write_inode(fs, ino, inode);
        return;
    }
    for (int i = 0; i < 12; i++)
    {
        if (inode->i_block_[i] != 0)
        {
            ext2__free_blk(fs, inode->i_block_[i]);
            inode->i_block_[i] = 0;
        }
    }
    u32 ptrs_per_blk = fs->blk_sz_ / 4;
    if (inode->i_block_[12] != 0)
    {
        u32 *ind_buf = (u32 *)malloc_kern(fs->blk_sz_);
        if (ind_buf)
        {
            if (ext2__read_blk(fs, inode->i_block_[12], (u8 *)ind_buf) == 0)
            {
                for (u32 i = 0; i < ptrs_per_blk; i++)
                {
                    if (ind_buf[i] != 0)
                        ext2__free_blk(fs, ind_buf[i]);
                }
            }
            mfree_kern(ind_buf);
        }
        ext2__free_blk(fs, inode->i_block_[12]);
        inode->i_block_[12] = 0;
    }
    if (inode->i_block_[13] != 0)
    {
        u32 *ind1 = (u32 *)malloc_kern(fs->blk_sz_);
        u32 *ind2 = (u32 *)malloc_kern(fs->blk_sz_);
        if (ind1 && ind2)
        {
            if (ext2__read_blk(fs, inode->i_block_[13], (u8 *)ind1) == 0)
            {
                for (u32 i = 0; i < ptrs_per_blk; i++)
                {
                    if (ind1[i] != 0)
                    {
                        if (ext2__read_blk(fs, ind1[i], (u8 *)ind2) == 0)
                        {
                            for (u32 j = 0; j < ptrs_per_blk; j++)
                            {
                                if (ind2[j] != 0)
                                    ext2__free_blk(fs, ind2[j]);
                            }
                        }
                        ext2__free_blk(fs, ind1[i]);
                    }
                }
            }
        }
        if (ind1)
            mfree_kern(ind1);
        if (ind2)
            mfree_kern(ind2);
        ext2__free_blk(fs, inode->i_block_[13]);
        inode->i_block_[13] = 0;
    }
    if (inode->i_block_[14] != 0)
    {
        ext2__free_indir_tree(fs, inode->i_block_[14], 3, 0);
        inode->i_block_[14] = 0;
    }
    inode->i_size_ = 0;
    inode->i_blocks_ = 0;
    ext2__write_inode(fs, ino, inode);
}
void ext2__inode_trunc_to(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode, u32 new_sz)
{
    if (new_sz == 0)
    {
        ext2__inode_trunc(fs, ino, inode);
        return;
    }
    u32 blk_sz = fs->blk_sz_;
    u32 sects_per_blk = blk_sz / 512U;
    u32 keep_blks = (new_sz + blk_sz - 1U) / blk_sz;
    u32 tail_off = new_sz % blk_sz;
    if (tail_off != 0)
    {
        u32 last_blk = ext2__fetch_blk_lba(fs, inode, keep_blks - 1U);
        if (last_blk != 0)
        {
            u8 *zbuf = (u8 *)malloc_kern(blk_sz);
            if (zbuf)
            {
                if (ext2__read_blk(fs, last_blk, zbuf) == 0)
                {
                    memset(zbuf + tail_off, 0, blk_sz - tail_off);
                    ext2__write_blk(fs, last_blk, zbuf);
                }
                mfree_kern(zbuf);
            }
        }
    }
    u32 freed_blks = 0;
    for (u32 i = keep_blks; i < 12U; i++)
    {
        if (inode->i_block_[i] != 0)
        {
            ext2__free_blk(fs, inode->i_block_[i]);
            inode->i_block_[i] = 0;
            freed_blks++;
        }
    }
    u32 ptrs_per_blk = blk_sz / 4U;
    if (inode->i_block_[12] != 0)
    {
        u32 ind_keep = (keep_blks > 12U) ? (keep_blks - 12U) : 0U;
        if (ind_keep < ptrs_per_blk)
        {
            u32 *ind_buf = (u32 *)malloc_kern(blk_sz);
            if (ind_buf)
            {
                if (ext2__read_blk(fs, inode->i_block_[12], (u8 *)ind_buf) == 0)
                {
                    for (u32 i = ind_keep; i < ptrs_per_blk; i++)
                    {
                        if (ind_buf[i] != 0)
                        {
                            ext2__free_blk(fs, ind_buf[i]);
                            ind_buf[i] = 0;
                            freed_blks++;
                        }
                    }
                    if (ind_keep > 0)
                        ext2__write_blk(fs, inode->i_block_[12], (const u8 *)ind_buf);
                }
                mfree_kern(ind_buf);
            }
            if (ind_keep == 0)
            {
                ext2__free_blk(fs, inode->i_block_[12]);
                inode->i_block_[12] = 0;
                freed_blks++;
            }
        }
    }
    if (inode->i_block_[13] != 0)
    {
        u32 dind_base = 12U + ptrs_per_blk;
        u32 dind_keep = (keep_blks > dind_base) ? (keep_blks - dind_base) : 0U;
        u32 *ind1 = (u32 *)malloc_kern(blk_sz);
        u32 *ind2 = (u32 *)malloc_kern(blk_sz);
        if (ind1 && ind2 && ext2__read_blk(fs, inode->i_block_[13], (u8 *)ind1) == 0)
        {
            u32 first_i1 = dind_keep / ptrs_per_blk;
            u32 first_i2 = dind_keep % ptrs_per_blk;
            bool is_ind1_dirty = false;
            for (u32 i = first_i1; i < ptrs_per_blk; i++)
            {
                if (ind1[i] == 0)
                    continue;
                u32 j_start = (i == first_i1) ? first_i2 : 0U;
                if (ext2__read_blk(fs, ind1[i], (u8 *)ind2) == 0)
                {
                    for (u32 j = j_start; j < ptrs_per_blk; j++)
                    {
                        if (ind2[j] != 0)
                        {
                            ext2__free_blk(fs, ind2[j]);
                            ind2[j] = 0;
                            freed_blks++;
                        }
                    }
                    if (j_start > 0)
                        ext2__write_blk(fs, ind1[i], (const u8 *)ind2);
                }
                if (j_start == 0)
                {
                    ext2__free_blk(fs, ind1[i]);
                    ind1[i] = 0;
                    freed_blks++;
                    is_ind1_dirty = true;
                }
            }
            if (dind_keep > 0 && is_ind1_dirty)
                ext2__write_blk(fs, inode->i_block_[13], (const u8 *)ind1);
        }
        if (ind1)
            mfree_kern(ind1);
        if (ind2)
            mfree_kern(ind2);
        if (dind_keep == 0)
        {
            ext2__free_blk(fs, inode->i_block_[13]);
            inode->i_block_[13] = 0;
            freed_blks++;
        }
    }
    if (inode->i_block_[14] != 0)
    {
        u64 tind_base = 12ULL + (u64)ptrs_per_blk + ((u64)ptrs_per_blk * (u64)ptrs_per_blk);
        if ((u64)keep_blks <= tind_base)
        {
            ext2__free_indir_tree(fs, inode->i_block_[14], 3, &freed_blks);
            inode->i_block_[14] = 0;
        }
    }
    u32 freed_sects = freed_blks * sects_per_blk;
    if (inode->i_blocks_ >= freed_sects)
        inode->i_blocks_ -= freed_sects;
    else
        inode->i_blocks_ = 0;
    inode->i_size_ = new_sz;
    inode->i_mtime_ = ext2__fetch_unix_time();
    ext2__write_inode(fs, ino, inode);
}
u32 ext2__inode_fetch_or_alloc_blk_ex(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode, u32 blk_idx, bool should_zero_data, bool should_write_inode)
{
    if (blk_idx < 12)
    {
        if (inode->i_block_[blk_idx] == 0)
        {
            u32 new_block = ext2__alloc_blk_ex(fs, should_zero_data);
            if (new_block == 0)
                return 0;
            inode->i_block_[blk_idx] = new_block;
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
            if (should_write_inode)
                ext2__write_inode(fs, ino, inode);
        }
        return inode->i_block_[blk_idx];
    }
    u32 ptrs_per_blk = fs->blk_sz_ / 4;
    blk_idx -= 12;
    if (blk_idx < ptrs_per_blk)
    {
        if (inode->i_block_[12] == 0)
        {
            u32 ind_block = ext2__alloc_blk_ex(fs, true);
            if (ind_block == 0)
                return 0;
            inode->i_block_[12] = ind_block;
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
            if (should_write_inode)
                ext2__write_inode(fs, ino, inode);
        }
        u32 *ind_buf = (u32 *)malloc_kern(fs->blk_sz_);
        if (!ind_buf)
            return 0;
        if (ext2__read_blk(fs, inode->i_block_[12], (u8 *)ind_buf) != 0)
        {
            mfree_kern(ind_buf);
            return 0;
        }
        if (ind_buf[blk_idx] == 0)
        {
            u32 new_data_blk = ext2__alloc_blk_ex(fs, should_zero_data);
            if (new_data_blk == 0)
            {
                mfree_kern(ind_buf);
                return 0;
            }
            ind_buf[blk_idx] = new_data_blk;
            ext2__write_blk(fs, inode->i_block_[12], (u8 *)ind_buf);
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
            if (should_write_inode)
                ext2__write_inode(fs, ino, inode);
        }
        u32 ret = ind_buf[blk_idx];
        mfree_kern(ind_buf);
        return ret;
    }
    blk_idx -= ptrs_per_blk;
    if (blk_idx < ptrs_per_blk * ptrs_per_blk)
    {
        if (inode->i_block_[13] == 0)
        {
            u32 dbl_ind = ext2__alloc_blk_ex(fs, true);
            if (dbl_ind == 0)
                return 0;
            inode->i_block_[13] = dbl_ind;
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
            if (should_write_inode)
                ext2__write_inode(fs, ino, inode);
        }
        u32 dbl_ind1 = blk_idx / ptrs_per_blk;
        u32 dbl_ind2 = blk_idx % ptrs_per_blk;
        u32 *ind_buf1 = (u32 *)malloc_kern(fs->blk_sz_);
        if (!ind_buf1)
            return 0;
        if (ext2__read_blk(fs, inode->i_block_[13], (u8 *)ind_buf1) != 0)
        {
            mfree_kern(ind_buf1);
            return 0;
        }
        if (ind_buf1[dbl_ind1] == 0)
        {
            u32 sec_blk = ext2__alloc_blk_ex(fs, true);
            if (sec_blk == 0)
            {
                mfree_kern(ind_buf1);
                return 0;
            }
            ind_buf1[dbl_ind1] = sec_blk;
            ext2__write_blk(fs, inode->i_block_[13], (u8 *)ind_buf1);
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
            if (should_write_inode)
                ext2__write_inode(fs, ino, inode);
        }
        u32 sec_ind_blk = ind_buf1[dbl_ind1];
        mfree_kern(ind_buf1);
        u32 *ind_buf2 = (u32 *)malloc_kern(fs->blk_sz_);
        if (!ind_buf2)
            return 0;
        if (ext2__read_blk(fs, sec_ind_blk, (u8 *)ind_buf2) != 0)
        {
            mfree_kern(ind_buf2);
            return 0;
        }
        if (ind_buf2[dbl_ind2] == 0)
        {
            u32 data_blk = ext2__alloc_blk_ex(fs, should_zero_data);
            if (data_blk == 0)
            {
                mfree_kern(ind_buf2);
                return 0;
            }
            ind_buf2[dbl_ind2] = data_blk;
            ext2__write_blk(fs, sec_ind_blk, (u8 *)ind_buf2);
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
            if (should_write_inode)
                ext2__write_inode(fs, ino, inode);
        }
        u32 ret = ind_buf2[dbl_ind2];
        mfree_kern(ind_buf2);
        return ret;
    }
    return 0;
}
u32 ext2__inode_fetch_or_alloc_blk(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode, u32 blk_idx)
{
    return ext2__inode_fetch_or_alloc_blk_ex(fs, ino, inode, blk_idx, true, true);
}
static u32 ext2__fetch_blk_lba_cached(struct ext2_fs_info *fs, struct ext2_inode *inode, u32 blk_idx, u32 *l1_blk, u32 **l1_buf, u32 *l2_blk, u32 **l2_buf)
{
    if (blk_idx < 12)
        return inode->i_block_[blk_idx];
    u32 ptrs_per_blk = fs->blk_sz_ / 4;
    blk_idx -= 12;
    if (blk_idx < ptrs_per_blk)
    {
        if (inode->i_block_[12] == 0)
            return 0;
        if (!*l1_buf)
        {
            *l1_buf = (u32 *)malloc_kern(fs->blk_sz_);
            if (!*l1_buf)
                return 0;
            *l1_blk = 0;
        }
        if (*l1_blk != inode->i_block_[12])
        {
            if (ext2__read_blk(fs, inode->i_block_[12], (u8 *)*l1_buf) != 0)
            {
                *l1_blk = 0;
                return 0;
            }
            *l1_blk = inode->i_block_[12];
        }
        return (*l1_buf)[blk_idx];
    }
    blk_idx -= ptrs_per_blk;
    if (blk_idx < ptrs_per_blk * ptrs_per_blk)
    {
        if (inode->i_block_[13] == 0)
            return 0;
        if (!*l1_buf)
        {
            *l1_buf = (u32 *)malloc_kern(fs->blk_sz_);
            if (!*l1_buf)
                return 0;
            *l1_blk = 0;
        }
        if (*l1_blk != inode->i_block_[13])
        {
            if (ext2__read_blk(fs, inode->i_block_[13], (u8 *)*l1_buf) != 0)
            {
                *l1_blk = 0;
                return 0;
            }
            *l1_blk = inode->i_block_[13];
        }
        u32 sec_lvl_blk = (*l1_buf)[blk_idx / ptrs_per_blk];
        if (sec_lvl_blk == 0)
            return 0;
        if (!*l2_buf)
        {
            *l2_buf = (u32 *)malloc_kern(fs->blk_sz_);
            if (!*l2_buf)
                return 0;
            *l2_blk = 0;
        }
        if (*l2_blk != sec_lvl_blk)
        {
            if (ext2__read_blk(fs, sec_lvl_blk, (u8 *)*l2_buf) != 0)
            {
                *l2_blk = 0;
                return 0;
            }
            *l2_blk = sec_lvl_blk;
        }
        return (*l2_buf)[blk_idx % ptrs_per_blk];
    }
    return 0;
}
int ext2__inode_read_data(struct ext2_fs_info *fs, struct ext2_inode *inode, u64 off, u32 count, u8 *out_buf)
{
    if (off >= inode->i_size_)
        return 0;
    if (off + count > inode->i_size_)
        count = (u32)(inode->i_size_ - off);
    u32 l1_blk = 0;
    u32 l2_blk = 0;
    u32 *l1_buf = 0;
    u32 *l2_buf = 0;
    u32 bytes_read = 0;
    u32 block_idx = (u32)(off / fs->blk_sz_);
    u32 block_off = (u32)(off % fs->blk_sz_);
    u32 max_contig = (fs->sects_per_blk_ > 0) ? (128U / fs->sects_per_blk_) : 1U;
    if (max_contig == 0)
        max_contig = 1U;
    while (bytes_read < count)
    {
        u32 rem = count - bytes_read;
        u32 phys_blk = ext2__fetch_blk_lba_cached(fs, inode, block_idx, &l1_blk, &l1_buf, &l2_blk, &l2_buf);
        if (block_off == 0 && rem >= fs->blk_sz_ && phys_blk != 0)
        {
            u32 run_blks = 1;
            u32 max_full = rem / fs->blk_sz_;
            if (max_full > max_contig)
                max_full = max_contig;
            while (run_blks < max_full)
            {
                u32 next_phys = ext2__fetch_blk_lba_cached(fs, inode, block_idx + run_blks, &l1_blk, &l1_buf, &l2_blk, &l2_buf);
                if (next_phys != phys_blk + run_blks)
                    break;
                run_blks++;
            }
            u32 total_sects = run_blks * fs->sects_per_blk_;
            u64 start_lba = (u64)phys_blk * (u64)fs->sects_per_blk_;
            if (bcache__read_sects(fs->drive_, start_lba, (u8)total_sects, out_buf + bytes_read) != 0)
            {
                if (l1_buf)
                    mfree_kern(l1_buf);
                if (l2_buf)
                    mfree_kern(l2_buf);
                return bytes_read > 0 ? (int)bytes_read : -err_io;
            }
            bytes_read += run_blks * fs->blk_sz_;
            block_idx += run_blks;
            continue;
        }
        u32 chunk = fs->blk_sz_ - block_off;
        if (chunk > rem)
            chunk = rem;
        if (phys_blk != 0)
        {
            u64 lba = (u64)phys_blk * (u64)fs->sects_per_blk_;
            if (bcache__read_bytes(fs->drive_, lba, block_off, chunk, out_buf + bytes_read) != 0)
            {
                if (l1_buf)
                    mfree_kern(l1_buf);
                if (l2_buf)
                    mfree_kern(l2_buf);
                return bytes_read > 0 ? (int)bytes_read : -err_io;
            }
        }
        else
        {
            memset(out_buf + bytes_read, 0, chunk);
        }
        bytes_read += chunk;
        block_idx++;
        block_off = 0;
    }
    if (l1_buf)
        mfree_kern(l1_buf);
    if (l2_buf)
        mfree_kern(l2_buf);
    return (int)bytes_read;
}
struct ext2_wr_cache
{
    u32 l1_blk_;
    u32 *l1_buf_;
    bool is_l1_dirty_;
    u32 l2_blk_;
    u32 *l2_buf_;
    bool is_l2_dirty_;
};
static void ext2__wr_flush_l1(struct ext2_fs_info *fs, struct ext2_wr_cache *wc)
{
    if (wc->is_l1_dirty_ && wc->l1_blk_ != 0 && wc->l1_buf_)
    {
        ext2__write_blk(fs, wc->l1_blk_, (const u8 *)wc->l1_buf_);
        wc->is_l1_dirty_ = false;
    }
}
static void ext2__wr_flush_l2(struct ext2_fs_info *fs, struct ext2_wr_cache *wc)
{
    if (wc->is_l2_dirty_ && wc->l2_blk_ != 0 && wc->l2_buf_)
    {
        ext2__write_blk(fs, wc->l2_blk_, (const u8 *)wc->l2_buf_);
        wc->is_l2_dirty_ = false;
    }
}
static bool ext2__try_wr_load_l1(struct ext2_fs_info *fs, struct ext2_wr_cache *wc, u32 blk)
{
    if (!wc->l1_buf_)
    {
        wc->l1_buf_ = (u32 *)malloc_kern(fs->blk_sz_);
        if (!wc->l1_buf_)
            return false;
        wc->l1_blk_ = 0;
        wc->is_l1_dirty_ = false;
    }
    if (wc->l1_blk_ == blk)
        return true;
    ext2__wr_flush_l1(fs, wc);
    if (ext2__read_blk(fs, blk, (u8 *)wc->l1_buf_) != 0)
    {
        wc->l1_blk_ = 0;
        return false;
    }
    wc->l1_blk_ = blk;
    return true;
}
static bool ext2__try_wr_load_l2(struct ext2_fs_info *fs, struct ext2_wr_cache *wc, u32 blk)
{
    if (!wc->l2_buf_)
    {
        wc->l2_buf_ = (u32 *)malloc_kern(fs->blk_sz_);
        if (!wc->l2_buf_)
            return false;
        wc->l2_blk_ = 0;
        wc->is_l2_dirty_ = false;
    }
    if (wc->l2_blk_ == blk)
        return true;
    ext2__wr_flush_l2(fs, wc);
    if (ext2__read_blk(fs, blk, (u8 *)wc->l2_buf_) != 0)
    {
        wc->l2_blk_ = 0;
        return false;
    }
    wc->l2_blk_ = blk;
    return true;
}
static u32 ext2__wr_map_run(struct ext2_fs_info *fs, struct ext2_inode *inode, struct ext2_wr_cache *wc, u32 blk_idx, u32 max_run, bool should_zero_data, const u8 *prewrite_buf, u32 *out_run, bool *out_prewritten)
{
    *out_run = 0;
    if (out_prewritten)
        *out_prewritten = false;
    u32 *ptrs = 0;
    u32 slot = 0;
    u32 slot_cap = 0;
    bool *is_dirty_flag = 0;
    u32 ptrs_per_blk = fs->blk_sz_ / 4U;
    if (blk_idx < 12U)
    {
        slot = blk_idx;
        slot_cap = 12U - blk_idx;
    }
    else if (blk_idx < 12U + ptrs_per_blk)
    {
        if (inode->i_block_[12] == 0)
        {
            u32 ind_blk = ext2__alloc_blk_ex(fs, true);
            if (ind_blk == 0)
                return 0;
            inode->i_block_[12] = ind_blk;
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
        }
        if (!ext2__try_wr_load_l1(fs, wc, inode->i_block_[12]))
            return 0;
        ptrs = wc->l1_buf_;
        slot = blk_idx - 12U;
        slot_cap = ptrs_per_blk - slot;
        is_dirty_flag = &wc->is_l1_dirty_;
    }
    else
    {
        u32 d_idx = blk_idx - 12U - ptrs_per_blk;
        if (d_idx >= ptrs_per_blk * ptrs_per_blk)
            return 0;
        if (inode->i_block_[13] == 0)
        {
            u32 dbl_blk = ext2__alloc_blk_ex(fs, true);
            if (dbl_blk == 0)
                return 0;
            inode->i_block_[13] = dbl_blk;
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
        }
        if (!ext2__try_wr_load_l1(fs, wc, inode->i_block_[13]))
            return 0;
        u32 i1 = d_idx / ptrs_per_blk;
        u32 i2 = d_idx % ptrs_per_blk;
        if (wc->l1_buf_[i1] == 0)
        {
            u32 sec_blk = ext2__alloc_blk_ex(fs, true);
            if (sec_blk == 0)
                return 0;
            wc->l1_buf_[i1] = sec_blk;
            wc->is_l1_dirty_ = true;
            inode->i_blocks_ += (fs->blk_sz_ / 512U);
        }
        if (!ext2__try_wr_load_l2(fs, wc, wc->l1_buf_[i1]))
            return 0;
        ptrs = wc->l2_buf_;
        slot = i2;
        slot_cap = ptrs_per_blk - i2;
        is_dirty_flag = &wc->is_l2_dirty_;
    }
    if (max_run > slot_cap)
        max_run = slot_cap;
    u32 cur_val = ptrs ? ptrs[slot] : inode->i_block_[slot];
    if (cur_val != 0)
    {
        u32 run = 1;
        while (run < max_run && (ptrs ? ptrs[slot + run] : inode->i_block_[slot + run]) == cur_val + run)
            run++;
        *out_run = run;
        return cur_val;
    }
    u32 holes = 1;
    while (holes < max_run && (ptrs ? ptrs[slot + holes] : inode->i_block_[slot + holes]) == 0)
        holes++;
    u32 got = 0;
    u32 first_blk = ext2__alloc_blk_run(fs, holes, should_zero_data, &got);
    if (first_blk == 0 || got == 0)
        return 0;
    if (prewrite_buf)
    {
        u32 total_sects = got * fs->sects_per_blk_;
        u64 start_lba = (u64)first_blk * (u64)fs->sects_per_blk_;
        if (bcache__write_sects(fs->drive_, start_lba, (u8)total_sects, prewrite_buf) != 0)
        {
            for (u32 k = 0; k < got; k++)
                ext2__free_blk(fs, first_blk + k);
            return 0;
        }
        if (out_prewritten)
            *out_prewritten = true;
    }
    for (u32 k = 0; k < got; k++)
    {
        if (ptrs)
            ptrs[slot + k] = first_blk + k;
        else
            inode->i_block_[slot + k] = first_blk + k;
    }
    inode->i_blocks_ += got * (fs->blk_sz_ / 512U);
    if (is_dirty_flag)
        *is_dirty_flag = true;
    *out_run = got;
    return first_blk;
}
int ext2__inode_write_data(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode, u64 off, u32 count, const u8 *buf)
{
    if (count == 0)
        return 0;
    if (off > 0x7FFFFFFFULL || count > 0x7FFFFFFFU || off + count > 0x7FFFFFFFULL)
        return -err_fbig;
    struct ext2_wr_cache wc;
    memset(&wc, 0, sizeof(wc));
    u32 bytes_written = 0;
    u32 block_idx = (u32)(off / fs->blk_sz_);
    u32 block_off = (u32)(off % fs->blk_sz_);
    u32 max_contig = (fs->sects_per_blk_ > 0) ? (128U / fs->sects_per_blk_) : 1U;
    if (max_contig == 0)
        max_contig = 1U;
    while (bytes_written < count)
    {
        u32 rem = count - bytes_written;
        if (block_off == 0 && rem >= fs->blk_sz_)
        {
            u32 max_run = rem / fs->blk_sz_;
            if (max_run > max_contig)
                max_run = max_contig;
            u32 run_blks = 0;
            bool was_prewritten = false;
            u32 phys_blk = ext2__wr_map_run(fs, inode, &wc, block_idx, max_run, false, buf + bytes_written, &run_blks, &was_prewritten);
            if (phys_blk == 0 || run_blks == 0)
                break;
            if (!was_prewritten)
            {
                u32 total_sects = run_blks * fs->sects_per_blk_;
                u64 start_lba = (u64)phys_blk * (u64)fs->sects_per_blk_;
                if (bcache__write_sects(fs->drive_, start_lba, (u8)total_sects, buf + bytes_written) != 0)
                {
                    ext2__wr_flush_l2(fs, &wc);
                    ext2__wr_flush_l1(fs, &wc);
                    if (wc.l1_buf_)
                        mfree_kern(wc.l1_buf_);
                    if (wc.l2_buf_)
                        mfree_kern(wc.l2_buf_);
                    return bytes_written > 0 ? (int)bytes_written : -err_io;
                }
            }
            bytes_written += run_blks * fs->blk_sz_;
            block_idx += run_blks;
            continue;
        }
        u32 chunk = fs->blk_sz_ - block_off;
        if (chunk > rem)
            chunk = rem;
        u32 run_blks = 0;
        u32 phys_blk = ext2__wr_map_run(fs, inode, &wc, block_idx, 1U, true, 0, &run_blks, 0);
        if (phys_blk == 0)
            break;
        u64 lba = (u64)phys_blk * (u64)fs->sects_per_blk_;
        if (bcache__write_bytes(fs->drive_, lba, block_off, chunk, buf + bytes_written) != 0)
        {
            ext2__wr_flush_l2(fs, &wc);
            ext2__wr_flush_l1(fs, &wc);
            if (wc.l1_buf_)
                mfree_kern(wc.l1_buf_);
            if (wc.l2_buf_)
                mfree_kern(wc.l2_buf_);
            return bytes_written > 0 ? (int)bytes_written : -err_io;
        }
        bytes_written += chunk;
        block_idx++;
        block_off = 0;
    }
    ext2__wr_flush_l2(fs, &wc);
    ext2__wr_flush_l1(fs, &wc);
    if (wc.l1_buf_)
        mfree_kern(wc.l1_buf_);
    if (wc.l2_buf_)
        mfree_kern(wc.l2_buf_);
    if (bytes_written == 0)
        return -err_nospc;
    if (off + bytes_written > inode->i_size_)
        inode->i_size_ = (u32)(off + bytes_written);
    inode->i_mtime_ = ext2__fetch_unix_time();
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        inode->i_mode_ &= (u16)~06000U;
    struct ext2_incore_inode *ic = ext2__find_incore__(fs, ino);
    if (ic)
    {
        if (&ic->inode_ != inode)
            ic->inode_ = *inode;
        ic->is_dirty_ = true;
    }
    else
    {
        ext2__write_inode(fs, ino, inode);
    }
    return (int)bytes_written;
}

// end