// ext4_block.c
// last updated: 26/12/2026
#include "ext4_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "mm/heap.h"
struct ext4_incore_inode *ext4_icache__ = 0;
smp_spinlock_t ext4_icache_lock__ = SMP_SPINLOCK_INIT;
#define EXT4_ICACHE_BUCKETS 4096
static i16 icache_buckets__[EXT4_ICACHE_BUCKETS];
static i16 icache_free_head__ = -1;
static bool is_icache_init__ = false;
static inline u32 icache_hash(const struct ext4_fs_info *fs, u32 ino)
{
    u64 k = ((u64)fs >> 4) ^ ((u64)ino * 2654435761ULL);
    return (u32)(k & (EXT4_ICACHE_BUCKETS - 1U));
}
static bool icache_init_locked__(void)
{
    if (is_icache_init__)
        return true;
    if (!ext4_icache__)
    {
        ext4_icache__ = (struct ext4_incore_inode *)malloc_kern(sizeof(struct ext4_incore_inode) * (usize)EXT4_INCORE_MAX);
        if (!ext4_icache__)
            return false;
        memset(ext4_icache__, 0, sizeof(struct ext4_incore_inode) * (usize)EXT4_INCORE_MAX);
    }
    for (int i = 0; i < EXT4_ICACHE_BUCKETS; i++)
        icache_buckets__[i] = -1;
    for (int i = 0; i < EXT4_INCORE_MAX; i++)
    {
        ext4_icache__[i].fs_ = 0;
        ext4_icache__[i].ino_ = 0;
        ext4_icache__[i].refcount_ = 0;
        ext4_icache__[i].hash_next_ = (i + 1 < EXT4_INCORE_MAX) ? (i16)(i + 1) : -1;
    }
    icache_free_head__ = 0;
    is_icache_init__ = true;
    return true;
}
struct ext4_incore_inode *ext4__icache_lookup_locked__(struct ext4_fs_info *fs, u32 ino)
{
    if (!icache_init_locked__())
        return 0;
    u32 b = icache_hash(fs, ino);
    i16 idx = icache_buckets__[b];
    while (idx >= 0)
    {
        if (ext4_icache__[idx].fs_ == fs && ext4_icache__[idx].ino_ == ino)
            return &ext4_icache__[idx];
        idx = ext4_icache__[idx].hash_next_;
    }
    return 0;
}
void ext4__icache_drop_locked__(struct ext4_incore_inode *ic)
{
    if (!ic || !ic->fs_ || !ext4_icache__)
        return;
    i16 idx = (i16)(ic - ext4_icache__);
    u32 b = icache_hash(ic->fs_, ic->ino_);
    i16 *pp = &icache_buckets__[b];
    while (*pp >= 0)
    {
        if (*pp == idx)
        {
            *pp = ic->hash_next_;
            break;
        }
        pp = &ext4_icache__[*pp].hash_next_;
    }
    ic->fs_ = 0;
    ic->ino_ = 0;
    ic->refcount_ = 0;
    ic->is_dirty_ = false;
    ic->is_unlinked_ = false;
    ic->hash_next_ = icache_free_head__;
    icache_free_head__ = idx;
}
struct ext4_incore_inode *ext4__icache_acquire(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, const u8 *raw_tail)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ext4_icache_lock__, &flags);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, ino);
    if (ic)
    {
        ic->refcount_++;
        spin_unlock_irqrestore(&ext4_icache_lock__, flags);
        return ic;
    }
    if (!ext4_icache__)
    {
        spin_unlock_irqrestore(&ext4_icache_lock__, flags);
        return 0;
    }
    if (icache_free_head__ < 0)
    {
        for (int i = 0; i < EXT4_INCORE_MAX; i++)
        {
            if (ext4_icache__[i].fs_ && ext4_icache__[i].refcount_ <= 0 && !ext4_icache__[i].is_dirty_)
            {
                ext4__icache_drop_locked__(&ext4_icache__[i]);
                break;
            }
        }
    }
    if (icache_free_head__ < 0)
    {
        spin_unlock_irqrestore(&ext4_icache_lock__, flags);
        return 0;
    }
    i16 slot = icache_free_head__;
    icache_free_head__ = ext4_icache__[slot].hash_next_;
    ic = &ext4_icache__[slot];
    ic->fs_ = fs;
    ic->ino_ = ino;
    ic->inode_ = *in;
    if (raw_tail)
        memcpy(ic->raw_tail_, raw_tail, EXT4_INODE_RAW_CAP);
    else
        memset(ic->raw_tail_, 0, EXT4_INODE_RAW_CAP);
    ic->refcount_ = 1;
    ic->is_dirty_ = false;
    ic->is_unlinked_ = false;
    u32 b = icache_hash(fs, ino);
    ic->hash_next_ = icache_buckets__[b];
    icache_buckets__[b] = slot;
    spin_unlock_irqrestore(&ext4_icache_lock__, flags);
    return ic;
}
void ext4__icache_inval_fs(struct ext4_fs_info *fs)
{
    if (!fs)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&ext4_icache_lock__, &flags);
    if (!icache_init_locked__())
    {
        spin_unlock_irqrestore(&ext4_icache_lock__, flags);
        return;
    }
    for (int i = 0; i < EXT4_INCORE_MAX; i++)
    {
        if (ext4_icache__[i].fs_ == fs)
            ext4__icache_drop_locked__(&ext4_icache__[i]);
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, flags);
}
u8 *ext4__bgd_ptr(struct ext4_fs_info *fs, u32 grp)
{
    if (!fs || !fs->bgd_raw_ || grp >= fs->num_groups_)
        return 0;
    return fs->bgd_raw_ + ((usize)grp * (usize)fs->desc_sz_);
}
u64 ext4__bgd_blk_bmp(struct ext4_fs_info *fs, u32 grp)
{
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return 0;
    u64 v = (u64)b->bg_block_bitmap_lo_;
    if (fs->desc_sz_ >= 64U)
        v |= ((u64)b->bg_block_bitmap_hi_ << 32);
    return v;
}
u64 ext4__bgd_ino_bmp(struct ext4_fs_info *fs, u32 grp)
{
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return 0;
    u64 v = (u64)b->bg_inode_bitmap_lo_;
    if (fs->desc_sz_ >= 64U)
        v |= ((u64)b->bg_inode_bitmap_hi_ << 32);
    return v;
}
u64 ext4__bgd_ino_tbl(struct ext4_fs_info *fs, u32 grp)
{
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return 0;
    u64 v = (u64)b->bg_inode_table_lo_;
    if (fs->desc_sz_ >= 64U)
        v |= ((u64)b->bg_inode_table_hi_ << 32);
    return v;
}
u32 ext4__bgd_free_blks(struct ext4_fs_info *fs, u32 grp)
{
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return 0;
    u32 v = (u32)b->bg_free_blocks_count_lo_;
    if (fs->desc_sz_ >= 64U)
        v |= ((u32)b->bg_free_blocks_count_hi_ << 16);
    return v;
}
u32 ext4__bgd_free_inos(struct ext4_fs_info *fs, u32 grp)
{
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return 0;
    u32 v = (u32)b->bg_free_inodes_count_lo_;
    if (fs->desc_sz_ >= 64U)
        v |= ((u32)b->bg_free_inodes_count_hi_ << 16);
    return v;
}
u32 ext4__bgd_used_dirs(struct ext4_fs_info *fs, u32 grp)
{
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return 0;
    u32 v = (u32)b->bg_used_dirs_count_lo_;
    if (fs->desc_sz_ >= 64U)
        v |= ((u32)b->bg_used_dirs_count_hi_ << 16);
    return v;
}
u16 ext4__bgd_flags(struct ext4_fs_info *fs, u32 grp)
{
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    return b ? b->bg_flags_ : 0U;
}
void ext4__bgd_mark_dirty(struct ext4_fs_info *fs, u32 grp)
{
    if (!fs || !fs->bgd_dirty_ || grp >= fs->num_groups_)
        return;
    u8 *ptr = ext4__bgd_ptr(fs, grp);
    if (ptr && (fs->has_csum_ || fs->has_gdt_csum_))
    {
        struct ext4_bgd *b = (struct ext4_bgd *)ptr;
        b->bg_checksum_ = ext4__bgd_csum(fs, grp, ptr);
    }
    u32 b_idx = (u32)(((u64)grp * (u64)fs->desc_sz_) / (u64)fs->blk_sz_);
    if (b_idx < fs->bgd_blocks_cnt_)
        fs->bgd_dirty_[b_idx] = 1U;
}
void ext4__bgd_set_free_blks(struct ext4_fs_info *fs, u32 grp, u32 v)
{
    struct ext4_bgd *b = (struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return;
    b->bg_free_blocks_count_lo_ = (u16)(v & 0xFFFFU);
    if (fs->desc_sz_ >= 64U)
        b->bg_free_blocks_count_hi_ = (u16)((v >> 16) & 0xFFFFU);
    ext4__bgd_mark_dirty(fs, grp);
}
void ext4__bgd_set_free_inos(struct ext4_fs_info *fs, u32 grp, u32 v)
{
    struct ext4_bgd *b = (struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return;
    b->bg_free_inodes_count_lo_ = (u16)(v & 0xFFFFU);
    if (fs->desc_sz_ >= 64U)
        b->bg_free_inodes_count_hi_ = (u16)((v >> 16) & 0xFFFFU);
    ext4__bgd_mark_dirty(fs, grp);
}
void ext4__bgd_set_used_dirs(struct ext4_fs_info *fs, u32 grp, u32 v)
{
    struct ext4_bgd *b = (struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return;
    b->bg_used_dirs_count_lo_ = (u16)(v & 0xFFFFU);
    if (fs->desc_sz_ >= 64U)
        b->bg_used_dirs_count_hi_ = (u16)((v >> 16) & 0xFFFFU);
    ext4__bgd_mark_dirty(fs, grp);
}
void ext4__bgd_set_flags(struct ext4_fs_info *fs, u32 grp, u16 v)
{
    struct ext4_bgd *b = (struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return;
    b->bg_flags_ = v;
    ext4__bgd_mark_dirty(fs, grp);
}
void ext4__bgd_set_bmp_csum(struct ext4_fs_info *fs, u32 grp, bool is_ino, u32 csum)
{
    struct ext4_bgd *b = (struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b || !fs->has_csum_)
        return;
    if (is_ino)
    {
        b->bg_inode_bitmap_csum_lo_ = (u16)(csum & 0xFFFFU);
        if (fs->desc_sz_ >= 64U)
            b->bg_inode_bitmap_csum_hi_ = (u16)((csum >> 16) & 0xFFFFU);
    }
    else
    {
        b->bg_block_bitmap_csum_lo_ = (u16)(csum & 0xFFFFU);
        if (fs->desc_sz_ >= 64U)
            b->bg_block_bitmap_csum_hi_ = (u16)((csum >> 16) & 0xFFFFU);
    }
    ext4__bgd_mark_dirty(fs, grp);
}
static u32 bgd_itable_unused(struct ext4_fs_info *fs, u32 grp)
{
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return 0;
    u32 v = (u32)b->bg_itable_unused_lo_;
    if (fs->desc_sz_ >= 64U)
        v |= ((u32)b->bg_itable_unused_hi_ << 16);
    return v;
}
static void bgd_set_itable_unused(struct ext4_fs_info *fs, u32 grp, u32 v)
{
    struct ext4_bgd *b = (struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return;
    b->bg_itable_unused_lo_ = (u16)(v & 0xFFFFU);
    if (fs->desc_sz_ >= 64U)
        b->bg_itable_unused_hi_ = (u16)((v >> 16) & 0xFFFFU);
    ext4__bgd_mark_dirty(fs, grp);
}
int ext4__read_blk(struct ext4_fs_info *fs, u64 blk_num, u8 *buf)
{
    if (!fs || !buf || blk_num >= fs->blocks_count_ || fs->sects_per_blk_ == 0 || blk_num > (0xFFFFFFFFFFFFFFFFULL / (u64)fs->sects_per_blk_))
        return -err_io;
    u64 lba = blk_num * (u64)fs->sects_per_blk_;
    return bcache__read_sects(fs->drive_, lba, (u8)fs->sects_per_blk_, buf);
}
int ext4__write_blk(struct ext4_fs_info *fs, u64 blk_num, const u8 *buf)
{
    if (!fs || !buf || blk_num >= fs->blocks_count_ || fs->sects_per_blk_ == 0 || blk_num > (0xFFFFFFFFFFFFFFFFULL / (u64)fs->sects_per_blk_))
        return -err_io;
    u64 lba = blk_num * (u64)fs->sects_per_blk_;
    return bcache__write_sects(fs->drive_, lba, (u8)fs->sects_per_blk_, buf);
}
int ext4__read_blks(struct ext4_fs_info *fs, u64 blk_num, u32 cnt, u8 *buf)
{
    if (!fs || !buf || cnt == 0 || fs->sects_per_blk_ == 0)
        return -err_io;
    if (blk_num >= fs->blocks_count_ || (u64)cnt > fs->blocks_count_ - blk_num)
        return -err_io;
    u64 sects = (u64)cnt * (u64)fs->sects_per_blk_;
    if (sects == 0 || sects > 255ULL || blk_num > (0xFFFFFFFFFFFFFFFFULL / (u64)fs->sects_per_blk_))
        return -err_io;
    u64 lba = blk_num * (u64)fs->sects_per_blk_;
    return bcache__read_sects(fs->drive_, lba, (u8)sects, buf);
}
int ext4__write_blks(struct ext4_fs_info *fs, u64 blk_num, u32 cnt, const u8 *buf)
{
    if (!fs || !buf || cnt == 0 || fs->sects_per_blk_ == 0)
        return -err_io;
    if (blk_num >= fs->blocks_count_ || (u64)cnt > fs->blocks_count_ - blk_num)
        return -err_io;
    u64 sects = (u64)cnt * (u64)fs->sects_per_blk_;
    if (sects == 0 || sects > 255ULL || blk_num > (0xFFFFFFFFFFFFFFFFULL / (u64)fs->sects_per_blk_))
        return -err_io;
    u64 lba = blk_num * (u64)fs->sects_per_blk_;
    return bcache__write_sects(fs->drive_, lba, (u8)sects, buf);
}
int ext4__flush_meta_locked(struct ext4_fs_info *fs)
{
    if (!fs || fs->is_ro_forced_)
        return 0;
    int err = 0;
    if (fs->is_sb_dirty_)
    {
        fs->sb_.s_free_blocks_count_lo_ = (u32)(fs->free_blocks_count_ & 0xFFFFFFFFULL);
        if (fs->has_64bit_)
            fs->sb_.s_free_blocks_count_hi_ = (u32)(fs->free_blocks_count_ >> 32);
        if (fs->has_csum_)
            fs->sb_.s_checksum_ = ext4__sb_csum(&fs->sb_);
        if (bcache__write_sects(fs->drive_, 2, 2, (const u8 *)&fs->sb_) != 0)
            err = -err_io;
        else
            fs->is_sb_dirty_ = false;
    }
    u64 bgd_blk = (fs->blk_sz_ == 1024U) ? 2ULL : 1ULL;
    for (u32 b = 0; b < fs->bgd_blocks_cnt_; b++)
    {
        if (fs->bgd_dirty_ && fs->bgd_dirty_[b])
        {
            if (ext4__write_blk(fs, bgd_blk + (u64)b, fs->bgd_raw_ + ((usize)b * (usize)fs->blk_sz_)) != 0)
                err = -err_io;
            else
                fs->bgd_dirty_[b] = 0;
        }
    }
    return err;
}
int ext4__read_inode_raw(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *out, u8 *out_raw)
{
    if (!fs || !out || ino == 0 || ino > fs->sb_.s_inodes_count_)
        return -err_noent;
    irq_flags_t icf;
    spin_lock_irqsave(&ext4_icache_lock__, &icf);
    struct ext4_incore_inode *ic = ext4__icache_lookup_locked__(fs, ino);
    if (ic)
    {
        *out = ic->inode_;
        if (out_raw)
            memcpy(out_raw, ic->raw_tail_, EXT4_INODE_RAW_CAP);
        spin_unlock_irqrestore(&ext4_icache_lock__, icf);
        return 0;
    }
    spin_unlock_irqrestore(&ext4_icache_lock__, icf);
    u32 grp = (ino - 1U) / fs->sb_.s_inodes_per_group_;
    u32 idx = (ino - 1U) % fs->sb_.s_inodes_per_group_;
    if (grp >= fs->num_groups_)
        return -err_noent;
    u64 itbl = ext4__bgd_ino_tbl(fs, grp);
    u64 byte_off = (u64)idx * (u64)fs->inode_sz_;
    u64 tbl_blk = itbl + (byte_off / (u64)fs->blk_sz_);
    u32 off_in_blk = (u32)(byte_off % (u64)fs->blk_sz_);
    if (tbl_blk >= fs->blocks_count_ || tbl_blk < itbl || off_in_blk + fs->inode_sz_ > fs->blk_sz_ || tbl_blk > (0xFFFFFFFFFFFFFFFFULL / (u64)fs->sects_per_blk_))
        return -err_io;
    u64 lba = tbl_blk * (u64)fs->sects_per_blk_;
    u8 raw[EXT4_INODE_RAW_CAP];
    u32 copy_sz = (fs->inode_sz_ <= EXT4_INODE_RAW_CAP) ? fs->inode_sz_ : EXT4_INODE_RAW_CAP;
    if (bcache__read_bytes(fs->drive_, lba, off_in_blk, copy_sz, raw) != 0)
        return -err_io;
    if (fs->has_csum_ && !is_ext4_inode_csum_ok(fs, ino, raw, copy_sz))
        return -err_io;
    memset(out, 0, sizeof(*out));
    u32 st_copy = (copy_sz < sizeof(*out)) ? copy_sz : (u32)sizeof(*out);
    memcpy(out, raw, st_copy);
    if (out_raw)
    {
        memset(out_raw, 0, EXT4_INODE_RAW_CAP);
        memcpy(out_raw, raw, copy_sz);
    }
    return 0;
}
int ext4__write_inode_raw(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, const u8 *raw_tail)
{
    if (!fs || !in || ino == 0 || ino > fs->sb_.s_inodes_count_)
        return -err_inval;
    u32 grp = (ino - 1U) / fs->sb_.s_inodes_per_group_;
    u32 idx = (ino - 1U) % fs->sb_.s_inodes_per_group_;
    if (grp >= fs->num_groups_)
        return -err_inval;
    u64 itbl = ext4__bgd_ino_tbl(fs, grp);
    u64 byte_off = (u64)idx * (u64)fs->inode_sz_;
    u64 tbl_blk = itbl + (byte_off / (u64)fs->blk_sz_);
    u32 off_in_blk = (u32)(byte_off % (u64)fs->blk_sz_);
    if (tbl_blk >= fs->blocks_count_ || tbl_blk < itbl || off_in_blk + fs->inode_sz_ > fs->blk_sz_ || tbl_blk > (0xFFFFFFFFFFFFFFFFULL / (u64)fs->sects_per_blk_))
        return -err_io;
    u64 lba = tbl_blk * (u64)fs->sects_per_blk_;
    u8 raw[EXT4_INODE_RAW_CAP];
    u32 copy_sz = (fs->inode_sz_ <= EXT4_INODE_RAW_CAP) ? fs->inode_sz_ : EXT4_INODE_RAW_CAP;
    if (raw_tail)
    {
        memcpy(raw, raw_tail, copy_sz);
    }
    else
    {
        if (bcache__read_bytes(fs->drive_, lba, off_in_blk, copy_sz, raw) != 0)
            memset(raw, 0, copy_sz);
    }
    u32 st_copy = (copy_sz < sizeof(*in)) ? copy_sz : (u32)sizeof(*in);
    memcpy(raw, in, st_copy);
    if (fs->has_csum_)
    {
        struct ext4_inode *rin = (struct ext4_inode *)raw;
        if (copy_sz >= 132U)
        {
            u32 max_extra = copy_sz - 128U;
            if (rin->i_extra_isize_ == 0)
            {
                u32 want = (fs->sb_.s_want_extra_isize_ >= 32U) ? (u32)fs->sb_.s_want_extra_isize_ : 32U;
                if (want > max_extra)
                    want = max_extra;
                rin->i_extra_isize_ = (u16)want;
            }
            else if ((u32)rin->i_extra_isize_ > max_extra)
            {
                rin->i_extra_isize_ = (u16)max_extra;
            }
        }
        u32 csum = ext4__inode_csum(fs, ino, raw, copy_sz);
        rin->i_checksum_lo_ = (u16)(csum & 0xFFFFU);
        if (copy_sz >= 132U && rin->i_extra_isize_ >= 4U)
            rin->i_checksum_hi_ = (u16)((csum >> 16) & 0xFFFFU);
    }
    int wrc = bcache__write_bytes(fs->drive_, lba, off_in_blk, copy_sz, raw);
    if (wrc == 0)
        ext4__pcache_update_ino(fs, ino, in);
    return wrc;
}
int ext4__read_inode(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *out)
{
    return ext4__read_inode_raw(fs, ino, out, 0);
}
int ext4__write_inode(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in)
{
    return ext4__write_inode_raw(fs, ino, in, 0);
}
void ext4__inode_add_blocks(struct ext4_fs_info *fs, struct ext4_inode *in, i64 delta_fs_blks)
{
    if (!fs || !in || delta_fs_blks == 0)
        return;
    u64 cur = (u64)in->i_blocks_lo_ | ((u64)in->i_blocks_high_ << 32);
    i64 delta_units = (in->i_flags_ & EXT4_FL_HUGE_FILE) ? delta_fs_blks : (delta_fs_blks * (i64)fs->sects_per_blk_);
    if (delta_units < 0 && (u64)(-delta_units) > cur)
        cur = 0;
    else
        cur = (u64)((i64)cur + delta_units);
    in->i_blocks_lo_ = (u32)(cur & 0xFFFFFFFFULL);
    in->i_blocks_high_ = (u16)((cur >> 32) & 0xFFFFU);
}
static bool is_sparse_super_grp(u32 grp)
{
    if (grp <= 1U)
        return true;
    static const u32 bases[3] = {3U, 5U, 7U};
    for (int i = 0; i < 3; i++)
    {
        u32 v = bases[i];
        while (v < grp)
            v *= bases[i];
        if (v == grp)
            return true;
    }
    return false;
}
static void init_uninit_blk_bmp(struct ext4_fs_info *fs, u32 grp, u8 *bmp)
{
    memset(bmp, 0, fs->blk_sz_);
    u64 grp_start = (u64)fs->sb_.s_first_data_block_ + (u64)grp * (u64)fs->sb_.s_blocks_per_group_;
    if (grp_start >= fs->blocks_count_)
    {
        memset(bmp, 0xFF, fs->blk_sz_);
        return;
    }
    u32 max_bits = fs->sb_.s_blocks_per_group_;
    if (grp_start + (u64)max_bits > fs->blocks_count_)
        max_bits = (u32)(fs->blocks_count_ - grp_start);
    bool has_sb = !(fs->sb_.s_feature_ro_compat_ & EXT4_RO_COMPAT_SPARSE_SUPER) || is_sparse_super_grp(grp);
    if (has_sb)
    {
        u32 meta_blks = 1U + fs->bgd_blocks_cnt_ + (u32)fs->sb_.s_reserved_gdt_blocks_;
        for (u32 b = 0; b < meta_blks && b < max_bits; b++)
            bmp[b / 8U] |= (u8)(1U << (b % 8U));
    }
    u32 it_blks = (u32)(((u64)fs->sb_.s_inodes_per_group_ * (u64)fs->inode_sz_ + fs->blk_sz_ - 1ULL) / fs->blk_sz_);
    u64 grp_end = grp_start + (u64)max_bits;
    for (u32 og = 0; og < fs->num_groups_; og++)
    {
        u64 bb = ext4__bgd_blk_bmp(fs, og);
        u64 ib = ext4__bgd_ino_bmp(fs, og);
        u64 it = ext4__bgd_ino_tbl(fs, og);
        if (bb >= grp_start && bb < grp_end)
        {
            u32 off = (u32)(bb - grp_start);
            bmp[off / 8U] |= (u8)(1U << (off % 8U));
        }
        if (ib >= grp_start && ib < grp_end)
        {
            u32 off = (u32)(ib - grp_start);
            bmp[off / 8U] |= (u8)(1U << (off % 8U));
        }
        if (it < grp_end && it + (u64)it_blks > grp_start)
        {
            u64 s = (it > grp_start) ? it : grp_start;
            u64 e = (it + (u64)it_blks < grp_end) ? (it + (u64)it_blks) : grp_end;
            for (u64 tb = s; tb < e; tb++)
            {
                u32 off = (u32)(tb - grp_start);
                bmp[off / 8U] |= (u8)(1U << (off % 8U));
            }
        }
    }
    for (u32 b = max_bits; b < fs->blk_sz_ * 8U; b++)
        bmp[b / 8U] |= (u8)(1U << (b % 8U));
}
u64 ext4__alloc_blk_run(struct ext4_fs_info *fs, u32 pref_grp, u32 max_cnt, u32 *out_cnt)
{
    if (out_cnt)
        *out_cnt = 0;
    if (!fs || fs->free_blocks_count_ == 0 || max_cnt == 0)
        return 0;
    if (max_cnt > EXT4_EXT_MAX_LEN)
        max_cnt = EXT4_EXT_MAX_LEN;
    if ((u64)max_cnt > fs->free_blocks_count_)
        max_cnt = (u32)fs->free_blocks_count_;
    bool is_bmp_heap = (fs->bmp_scratch_ == 0);
    u8 *bmp = is_bmp_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->bmp_scratch_;
    if (!bmp)
        return 0;
    u32 start_g = (pref_grp < fs->num_groups_) ? pref_grp : (fs->last_alloc_grp_ % fs->num_groups_);
    u32 bmp_bytes = (fs->sb_.s_blocks_per_group_ + 7U) / 8U;
    for (u32 pass = 0; pass < 2U; pass++)
    {
        for (u32 off_g = 0; off_g < fs->num_groups_; off_g++)
        {
            u32 g = (start_g + off_g) % fs->num_groups_;
            u32 grp_free = ext4__bgd_free_blks(fs, g);
            if (grp_free == 0)
                continue;
            u16 gflags = ext4__bgd_flags(fs, g);
            bool is_uninit = (gflags & EXT4_BG_BLOCK_UNINIT) != 0;
            if (pass == 0 && is_uninit)
                continue;
            u64 bmp_blk = ext4__bgd_blk_bmp(fs, g);
            if (is_uninit)
                init_uninit_blk_bmp(fs, g, bmp);
            else if (ext4__read_blk(fs, bmp_blk, bmp) != 0 || !is_ext4_bmp_csum_ok(fs, g, false, bmp, bmp_bytes))
                continue;
            u64 grp_start = (u64)fs->sb_.s_first_data_block_ + (u64)g * (u64)fs->sb_.s_blocks_per_group_;
            if (grp_start >= fs->blocks_count_)
                continue;
            u32 max_bits = fs->sb_.s_blocks_per_group_;
            if (grp_start + (u64)max_bits > fs->blocks_count_)
                max_bits = (u32)(fs->blocks_count_ - grp_start);
            for (u32 b = 0; b < max_bits; b++)
            {
                if (bmp[b / 8U] & (1U << (b % 8U)))
                    continue;
                u64 pblk = grp_start + (u64)b;
                if (pblk == 0 || pblk >= fs->blocks_count_)
                    continue;
                u32 run = 0;
                u32 lim = max_cnt;
                if (lim > grp_free)
                    lim = grp_free;
                while (run < lim && (b + run) < max_bits && (pblk + (u64)run) < fs->blocks_count_)
                {
                    u32 bit = b + run;
                    if (bmp[bit / 8U] & (1U << (bit % 8U)))
                        break;
                    run++;
                }
                if (run == 0)
                    continue;
                for (u32 k = 0; k < run; k++)
                {
                    u32 bit = b + k;
                    bmp[bit / 8U] |= (u8)(1U << (bit % 8U));
                }
                if (ext4__write_blk(fs, bmp_blk, bmp) != 0)
                {
                    if (is_bmp_heap)
                        mfree_kern(bmp);
                    return 0;
                }
                if (is_uninit)
                    ext4__bgd_set_flags(fs, g, (u16)(gflags & ~EXT4_BG_BLOCK_UNINIT));
                ext4__bgd_set_bmp_csum(fs, g, false, ext4__bitmap_csum(fs, bmp, bmp_bytes));
                ext4__bgd_set_free_blks(fs, g, grp_free - run);
                fs->free_blocks_count_ -= (u64)run;
                fs->is_sb_dirty_ = true;
                fs->last_alloc_grp_ = g;
                if (is_bmp_heap)
                    mfree_kern(bmp);
                if (out_cnt)
                    *out_cnt = run;
                return pblk;
            }
        }
    }
    if (is_bmp_heap)
        mfree_kern(bmp);
    return 0;
}
u64 ext4__alloc_blk(struct ext4_fs_info *fs, u32 pref_grp)
{
    u32 got = 0;
    return ext4__alloc_blk_run(fs, pref_grp, 1U, &got);
}
void ext4__free_blk(struct ext4_fs_info *fs, u64 blk_num)
{
    if (!fs || blk_num < (u64)fs->sb_.s_first_data_block_ || blk_num >= fs->blocks_count_)
        return;
    u64 rel = blk_num - (u64)fs->sb_.s_first_data_block_;
    u32 g = (u32)(rel / (u64)fs->sb_.s_blocks_per_group_);
    u32 b = (u32)(rel % (u64)fs->sb_.s_blocks_per_group_);
    if (g >= fs->num_groups_ || (ext4__bgd_flags(fs, g) & EXT4_BG_BLOCK_UNINIT))
        return;
    bool is_bmp_heap = (fs->bmp_scratch_ == 0);
    u8 *bmp = is_bmp_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->bmp_scratch_;
    if (!bmp)
        return;
    u64 bmp_blk = ext4__bgd_blk_bmp(fs, g);
    u32 bmp_bytes = (fs->sb_.s_blocks_per_group_ + 7U) / 8U;
    if (ext4__read_blk(fs, bmp_blk, bmp) == 0 && is_ext4_bmp_csum_ok(fs, g, false, bmp, bmp_bytes) && (bmp[b / 8U] & (1U << (b % 8U))))
    {
        bmp[b / 8U] &= (u8) ~(1U << (b % 8U));
        if (ext4__write_blk(fs, bmp_blk, bmp) == 0)
        {
            ext4__bgd_set_bmp_csum(fs, g, false, ext4__bitmap_csum(fs, bmp, bmp_bytes));
            ext4__bgd_set_free_blks(fs, g, ext4__bgd_free_blks(fs, g) + 1U);
            fs->free_blocks_count_++;
            fs->is_sb_dirty_ = true;
        }
    }
    if (is_bmp_heap)
        mfree_kern(bmp);
}
u32 ext4__alloc_inode(struct ext4_fs_info *fs, u32 pref_grp, bool is_dir)
{
    if (!fs || fs->sb_.s_free_inodes_count_ == 0)
        return 0;
    bool is_bmp_heap = (fs->bmp_scratch_ == 0);
    u8 *bmp = is_bmp_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->bmp_scratch_;
    if (!bmp)
        return 0;
    u32 start_g = (pref_grp < fs->num_groups_) ? pref_grp : 0U;
    u32 ipg = fs->sb_.s_inodes_per_group_;
    u32 bmp_bytes = (ipg + 7U) / 8U;
    for (u32 pass = 0; pass < 2U; pass++)
    {
        for (u32 off_g = 0; off_g < fs->num_groups_; off_g++)
        {
            u32 g = (start_g + off_g) % fs->num_groups_;
            if (ext4__bgd_free_inos(fs, g) == 0)
                continue;
            u16 gflags = ext4__bgd_flags(fs, g);
            bool is_uninit = (gflags & EXT4_BG_INODE_UNINIT) != 0;
            if (pass == 0 && is_uninit)
                continue;
            u64 bmp_blk = ext4__bgd_ino_bmp(fs, g);
            if (is_uninit)
            {
                memset(bmp, 0, fs->blk_sz_);
                for (u32 b = ipg; b < fs->blk_sz_ * 8U; b++)
                    bmp[b / 8U] |= (u8)(1U << (b % 8U));
            }
            else if (ext4__read_blk(fs, bmp_blk, bmp) != 0 || !is_ext4_bmp_csum_ok(fs, g, true, bmp, bmp_bytes))
            {
                continue;
            }
            u32 first_b = 0U;
            if (g == 0)
            {
                u32 fi = (fs->sb_.s_first_ino_ >= 11U) ? fs->sb_.s_first_ino_ : 11U;
                first_b = fi - 1U;
            }
            for (u32 b = first_b; b < ipg; b++)
            {
                if (!(bmp[b / 8U] & (1U << (b % 8U))))
                {
                    u32 ino = g * ipg + b + 1U;
                    if (ino == 0 || ino > fs->sb_.s_inodes_count_)
                        continue;
                    if (is_uninit && !(gflags & EXT4_BG_INODE_ZEROED))
                    {
                        u8 *z = (u8 *)malloc_kern(fs->blk_sz_);
                        if (z)
                        {
                            memset(z, 0, fs->blk_sz_);
                            u64 it = ext4__bgd_ino_tbl(fs, g);
                            u32 it_blks = (u32)(((u64)ipg * (u64)fs->inode_sz_ + fs->blk_sz_ - 1ULL) / fs->blk_sz_);
                            for (u32 k = 0; k < it_blks; k++)
                                ext4__write_blk(fs, it + (u64)k, z);
                            mfree_kern(z);
                        }
                        gflags |= EXT4_BG_INODE_ZEROED;
                    }
                    bmp[b / 8U] |= (u8)(1U << (b % 8U));
                    if (ext4__write_blk(fs, bmp_blk, bmp) != 0)
                    {
                        if (is_bmp_heap)
                            mfree_kern(bmp);
                        return 0;
                    }
                    if (is_uninit)
                        ext4__bgd_set_flags(fs, g, (u16)(gflags & ~EXT4_BG_INODE_UNINIT));
                    u32 unused = bgd_itable_unused(fs, g);
                    if (unused > ipg)
                        unused = ipg;
                    u32 used_top = ipg - unused;
                    if (b + 1U > used_top)
                        bgd_set_itable_unused(fs, g, ipg - (b + 1U));
                    ext4__bgd_set_bmp_csum(fs, g, true, ext4__bitmap_csum(fs, bmp, bmp_bytes));
                    ext4__bgd_set_free_inos(fs, g, ext4__bgd_free_inos(fs, g) - 1U);
                    if (is_dir)
                        ext4__bgd_set_used_dirs(fs, g, ext4__bgd_used_dirs(fs, g) + 1U);
                    fs->sb_.s_free_inodes_count_--;
                    fs->is_sb_dirty_ = true;
                    if (is_bmp_heap)
                        mfree_kern(bmp);
                    return ino;
                }
            }
        }
    }
    if (is_bmp_heap)
        mfree_kern(bmp);
    return 0;
}
void ext4__free_inode(struct ext4_fs_info *fs, u32 ino, bool is_dir)
{
    if (!fs || ino == 0 || ino > fs->sb_.s_inodes_count_)
        return;
    u32 ipg = fs->sb_.s_inodes_per_group_;
    u32 g = (ino - 1U) / ipg;
    u32 b = (ino - 1U) % ipg;
    if (g >= fs->num_groups_ || (ext4__bgd_flags(fs, g) & EXT4_BG_INODE_UNINIT))
        return;
    bool is_bmp_heap = (fs->bmp_scratch_ == 0);
    u8 *bmp = is_bmp_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->bmp_scratch_;
    if (!bmp)
        return;
    u64 bmp_blk = ext4__bgd_ino_bmp(fs, g);
    u32 bmp_bytes = (ipg + 7U) / 8U;
    if (ext4__read_blk(fs, bmp_blk, bmp) == 0 && is_ext4_bmp_csum_ok(fs, g, true, bmp, bmp_bytes) && (bmp[b / 8U] & (1U << (b % 8U))))
    {
        bmp[b / 8U] &= (u8) ~(1U << (b % 8U));
        if (ext4__write_blk(fs, bmp_blk, bmp) == 0)
        {
            ext4__bgd_set_bmp_csum(fs, g, true, ext4__bitmap_csum(fs, bmp, bmp_bytes));
            ext4__bgd_set_free_inos(fs, g, ext4__bgd_free_inos(fs, g) + 1U);
            if (is_dir && ext4__bgd_used_dirs(fs, g) > 0)
                ext4__bgd_set_used_dirs(fs, g, ext4__bgd_used_dirs(fs, g) - 1U);
            fs->sb_.s_free_inodes_count_++;
            fs->is_sb_dirty_ = true;
        }
    }
    if (is_bmp_heap)
        mfree_kern(bmp);
}
int ext4__inode_read_data(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, u64 off, u32 sz, u8 *buf)
{
    if (!fs || !in || !buf)
        return -err_inval;
    u64 fsz = ext4__inode_size(in);
    u64 max_sz = (u64)0xFFFFFFFFULL * (u64)fs->blk_sz_;
    if (fsz > max_sz)
        fsz = max_sz;
    if (off >= fsz || sz == 0)
        return 0;
    if ((u64)sz > fsz - off)
        sz = (u32)(fsz - off);
    u8 *blk_buf = fs->io_scratch_;
    bool is_blk_heap = false;
    u32 max_io_blks = (fs->sects_per_blk_ > 0) ? (255U / fs->sects_per_blk_) : 1U;
    if (max_io_blks == 0)
        max_io_blks = 1U;
    u32 done = 0;
    while (done < sz)
    {
        u64 cur_off = off + (u64)done;
        u32 lblk = (u32)(cur_off / (u64)fs->blk_sz_);
        u32 boff = (u32)(cur_off % (u64)fs->blk_sz_);
        u32 rem = sz - done;
        if (boff == 0 && rem >= fs->blk_sz_)
        {
            u32 want_blks = rem / fs->blk_sz_;
            if (want_blks > max_io_blks)
                want_blks = max_io_blks;
            u64 pblk = 0;
            u32 run = 0;
            bool is_unw = false;
            int mrc = ext4__map_run_ro(fs, ino, in, lblk, want_blks, &pblk, &run, &is_unw);
            if (mrc != 0)
            {
                if (is_blk_heap && blk_buf)
                    mfree_kern(blk_buf);
                return (done > 0) ? (int)done : mrc;
            }
            if (run == 0)
                run = 1U;
            if (run > want_blks)
                run = want_blks;
            u32 bytes = run * fs->blk_sz_;
            if (pblk == 0 || is_unw)
            {
                memset(buf + done, 0, bytes);
            }
            else if (ext4__read_blks(fs, pblk, run, buf + done) != 0)
            {
                if (is_blk_heap && blk_buf)
                    mfree_kern(blk_buf);
                return (done > 0) ? (int)done : -err_io;
            }
            done += bytes;
            continue;
        }
        u32 chunk = fs->blk_sz_ - boff;
        if (chunk > rem)
            chunk = rem;
        u64 pblk = 0;
        bool is_unw = false;
        int mrc = ext4__map_blk_ro(fs, ino, in, lblk, &pblk, &is_unw);
        if (mrc != 0)
        {
            if (is_blk_heap && blk_buf)
                mfree_kern(blk_buf);
            return (done > 0) ? (int)done : mrc;
        }
        if (pblk == 0 || is_unw)
        {
            memset(buf + done, 0, chunk);
        }
        else
        {
            if (!blk_buf)
            {
                blk_buf = (u8 *)malloc_kern(fs->blk_sz_);
                if (!blk_buf)
                    return (done > 0) ? (int)done : -err_nomem;
                is_blk_heap = true;
            }
            if (ext4__read_blk(fs, pblk, blk_buf) != 0)
            {
                if (is_blk_heap)
                    mfree_kern(blk_buf);
                return (done > 0) ? (int)done : -err_io;
            }
            memcpy(buf + done, blk_buf + boff, chunk);
        }
        done += chunk;
    }
    if (is_blk_heap && blk_buf)
        mfree_kern(blk_buf);
    return (int)done;
}
int ext4__inode_write_data(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u64 off, u32 sz, const u8 *buf)
{
    if (!fs || !in || !buf)
        return -err_inval;
    if (fs->is_ro_forced_)
        return -err_rofs;
    if (sz == 0)
        return 0;
    u64 max_sz = (u64)0xFFFFFFFFULL * (u64)fs->blk_sz_;
    if (off > max_sz || (u64)sz > max_sz - off)
        return -err_inval;
    u8 *blk_buf = fs->io_scratch_;
    bool is_blk_heap = false;
    u32 max_io_blks = (fs->sects_per_blk_ > 0) ? (255U / fs->sects_per_blk_) : 1U;
    if (max_io_blks == 0)
        max_io_blks = 1U;
    u32 done = 0;
    while (done < sz)
    {
        u64 cur_off = off + (u64)done;
        u32 lblk = (u32)(cur_off / (u64)fs->blk_sz_);
        u32 boff = (u32)(cur_off % (u64)fs->blk_sz_);
        u32 rem = sz - done;
        if (boff == 0 && rem >= fs->blk_sz_)
        {
            u32 want_blks = rem / fs->blk_sz_;
            if (want_blks > max_io_blks)
                want_blks = max_io_blks;
            u32 got_blks = 0;
            int wrc = ext4__write_run_alloc(fs, ino, in, lblk, want_blks, buf + done, &got_blks);
            if (wrc != 0 || got_blks == 0)
            {
                if (is_blk_heap && blk_buf)
                    mfree_kern(blk_buf);
                return (done > 0) ? (int)done : (wrc ? wrc : -err_nospc);
            }
            done += got_blks * fs->blk_sz_;
            continue;
        }
        u32 chunk = fs->blk_sz_ - boff;
        if (chunk > rem)
            chunk = rem;
        u64 pblk = 0;
        int mrc = ext4__map_blk_alloc(fs, ino, in, lblk, &pblk);
        if (mrc != 0 || pblk == 0)
        {
            if (is_blk_heap && blk_buf)
                mfree_kern(blk_buf);
            return (done > 0) ? (int)done : (mrc ? mrc : -err_nospc);
        }
        if (!blk_buf)
        {
            blk_buf = (u8 *)malloc_kern(fs->blk_sz_);
            if (!blk_buf)
                return (done > 0) ? (int)done : -err_nomem;
            is_blk_heap = true;
        }
        if (ext4__read_blk(fs, pblk, blk_buf) != 0)
        {
            if (is_blk_heap)
                mfree_kern(blk_buf);
            return (done > 0) ? (int)done : -err_io;
        }
        memcpy(blk_buf + boff, buf + done, chunk);
        if (ext4__write_blk(fs, pblk, blk_buf) != 0)
        {
            if (is_blk_heap)
                mfree_kern(blk_buf);
            return (done > 0) ? (int)done : -err_io;
        }
        done += chunk;
    }
    if (is_blk_heap && blk_buf)
        mfree_kern(blk_buf);
    u64 end_off = off + (u64)done;
    if (end_off > ext4__inode_size(in))
        ext4__inode_set_size(in, end_off);
    in->i_mtime_ = vfs__fetch_unix_time();
    in->i_ctime_ = in->i_mtime_;
    return (int)done;
}
void ext4__inode_trunc_to(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u64 new_sz)
{
    if (!fs || !in)
        return;
    u64 old_sz = ext4__inode_size(in);
    if (new_sz < old_sz)
    {
        u64 kb64 = (new_sz / (u64)fs->blk_sz_) + ((new_sz % (u64)fs->blk_sz_) ? 1ULL : 0ULL);
        u32 keep_blks = (kb64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (u32)kb64;
        ext4__trunc_blocks(fs, ino, in, keep_blks);
        u32 tail_off = (u32)(new_sz % (u64)fs->blk_sz_);
        if (tail_off > 0)
        {
            u64 pblk = 0;
            bool is_unw = false;
            if (ext4__map_blk_ro(fs, ino, in, keep_blks - 1U, &pblk, &is_unw) == 0 && pblk != 0 && !is_unw)
            {
                u8 *blk_buf = (u8 *)malloc_kern(fs->blk_sz_);
                if (blk_buf)
                {
                    if (ext4__read_blk(fs, pblk, blk_buf) == 0)
                    {
                        memset(blk_buf + tail_off, 0, fs->blk_sz_ - tail_off);
                        ext4__write_blk(fs, pblk, blk_buf);
                    }
                    mfree_kern(blk_buf);
                }
            }
        }
    }
    ext4__inode_set_size(in, new_sz);
    in->i_mtime_ = vfs__fetch_unix_time();
    in->i_ctime_ = in->i_mtime_;
}

// end