// ext4_extent.c
// last updated: 23/12/2026
#include "ext4_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "mm/heap.h"
static inline u64 ext_leaf_pblk(const struct ext4_extent *ex)
{
    return (u64)ex->ee_start_lo_ | ((u64)ex->ee_start_hi_ << 32);
}
static inline void ext_leaf_set_pblk(struct ext4_extent *ex, u64 pblk)
{
    ex->ee_start_lo_ = (u32)(pblk & 0xFFFFFFFFULL);
    ex->ee_start_hi_ = (u16)((pblk >> 32) & 0xFFFFU);
}
static inline u64 ext_idx_leaf(const struct ext4_extent_idx *ix)
{
    return (u64)ix->ei_leaf_lo_ | ((u64)ix->ei_leaf_hi_ << 32);
}
static inline void ext_idx_set_leaf(struct ext4_extent_idx *ix, u64 leaf)
{
    ix->ei_leaf_lo_ = (u32)(leaf & 0xFFFFFFFFULL);
    ix->ei_leaf_hi_ = (u16)((leaf >> 32) & 0xFFFFU);
}
static inline u32 ext_actual_len(u16 raw_len, bool *out_unwritten)
{
    if (raw_len > EXT4_EXT_MAX_LEN)
    {
        if (out_unwritten)
            *out_unwritten = true;
        return (u32)(raw_len - EXT4_EXT_MAX_LEN);
    }
    if (out_unwritten)
        *out_unwritten = false;
    return (u32)raw_len;
}
static inline u16 ext_blk_max_entries(const struct ext4_fs_info *fs)
{
    u32 tail = fs->has_csum_ ? (u32)sizeof(struct ext4_extent_tail) : 0U;
    u32 avail = fs->blk_sz_ - (u32)sizeof(struct ext4_extent_header) - tail;
    return (u16)(avail / 12U);
}
static bool is_valid_ext_hdr(const struct ext4_fs_info *fs, const struct ext4_extent_header *eh, u16 exp_depth, bool is_root)
{
    if (!fs || !eh)
        return false;
    if (eh->eh_magic_ != EXT4_EXT_MAGIC)
        return false;
    if (eh->eh_depth_ > 5U || eh->eh_depth_ != exp_depth)
        return false;
    u16 cap = is_root ? 4U : ext_blk_max_entries(fs);
    if (eh->eh_max_ < 2U || eh->eh_max_ > cap)
        return false;
    if (eh->eh_entries_ > eh->eh_max_)
        return false;
    return true;
}
static int legacy_map_blk_ro(struct ext4_fs_info *fs, const struct ext4_inode *in, u32 lblk, u64 *out_pblk)
{
    *out_pblk = 0;
    if (lblk < 12U)
    {
        *out_pblk = (u64)in->i_block_[lblk];
        return 0;
    }
    u32 ppb = fs->blk_sz_ / 4U;
    bool is_buf_heap = (fs->ext_scratch_ == 0);
    u8 *buf = is_buf_heap ? (u8 *)malloc_kern(fs->blk_sz_) : fs->ext_scratch_;
    if (!buf)
        return -err_nomem;
    u32 rem = lblk - 12U;
    if (rem < ppb)
    {
        if (in->i_block_[12] && ext4__read_blk(fs, (u64)in->i_block_[12], buf) == 0)
            *out_pblk = (u64)((u32 *)buf)[rem];
        if (is_buf_heap)
            mfree_kern(buf);
        return 0;
    }
    rem -= ppb;
    u64 ppb2 = (u64)ppb * (u64)ppb;
    if ((u64)rem < ppb2)
    {
        if (in->i_block_[13] && ext4__read_blk(fs, (u64)in->i_block_[13], buf) == 0)
        {
            u32 l1 = ((u32 *)buf)[rem / ppb];
            if (l1 && ext4__read_blk(fs, (u64)l1, buf) == 0)
                *out_pblk = (u64)((u32 *)buf)[rem % ppb];
        }
        if (is_buf_heap)
            mfree_kern(buf);
        return 0;
    }
    rem -= (u32)ppb2;
    if (in->i_block_[14] && ext4__read_blk(fs, (u64)in->i_block_[14], buf) == 0)
    {
        u32 idx1 = rem / (u32)ppb2;
        u32 r1 = rem % (u32)ppb2;
        if (idx1 < ppb)
        {
            u32 l1 = ((u32 *)buf)[idx1];
            if (l1 && ext4__read_blk(fs, (u64)l1, buf) == 0)
            {
                u32 l2 = ((u32 *)buf)[r1 / ppb];
                if (l2 && ext4__read_blk(fs, (u64)l2, buf) == 0)
                    *out_pblk = (u64)((u32 *)buf)[r1 % ppb];
            }
        }
    }
    if (is_buf_heap)
        mfree_kern(buf);
    return 0;
}
int ext4__map_blk_ro(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, u32 lblk, u64 *out_pblk, bool *out_unwritten)
{
    *out_pblk = 0;
    if (out_unwritten)
        *out_unwritten = false;
    if (!(in->i_flags_ & EXT4_FL_EXTENTS))
        return legacy_map_blk_ro(fs, in, lblk, out_pblk);
    const struct ext4_extent_header *eh = (const struct ext4_extent_header *)in->i_block_;
    if (eh->eh_depth_ > 5U || !is_valid_ext_hdr(fs, eh, eh->eh_depth_, true))
        return -err_io;
    u8 *blk_buf = fs->ext_scratch_;
    bool is_blk_heap = false;
    u16 depth = eh->eh_depth_;
    u64 prev_pblk = 0;
    while (depth > 0)
    {
        if (eh->eh_entries_ == 0)
        {
            if (is_blk_heap && blk_buf)
                mfree_kern(blk_buf);
            return 0;
        }
        const struct ext4_extent_idx *idxs = (const struct ext4_extent_idx *)(eh + 1);
        int chosen = -1;
        for (u16 i = 0; i < eh->eh_entries_; i++)
        {
            if (idxs[i].ei_block_ <= lblk)
                chosen = (int)i;
            else
                break;
        }
        if (chosen < 0)
        {
            if (is_blk_heap && blk_buf)
                mfree_kern(blk_buf);
            return 0;
        }
        u64 child_pblk = ext_idx_leaf(&idxs[chosen]);
        if (child_pblk == 0 || child_pblk == prev_pblk)
        {
            if (is_blk_heap && blk_buf)
                mfree_kern(blk_buf);
            return -err_io;
        }
        if (!blk_buf)
        {
            blk_buf = (u8 *)malloc_kern(fs->blk_sz_);
            if (!blk_buf)
                return -err_nomem;
            is_blk_heap = true;
        }
        if (ext4__read_blk(fs, child_pblk, blk_buf) != 0)
        {
            if (is_blk_heap)
                mfree_kern(blk_buf);
            return -err_io;
        }
        if (!is_ext4_extent_blk_csum_ok(fs, ino, in->i_generation_, blk_buf))
        {
            if (is_blk_heap)
                mfree_kern(blk_buf);
            return -err_io;
        }
        eh = (const struct ext4_extent_header *)blk_buf;
        if (!is_valid_ext_hdr(fs, eh, (u16)(depth - 1U), false))
        {
            if (is_blk_heap)
                mfree_kern(blk_buf);
            return -err_io;
        }
        prev_pblk = child_pblk;
        depth--;
    }
    const struct ext4_extent *exts = (const struct ext4_extent *)(eh + 1);
    for (u16 i = 0; i < eh->eh_entries_; i++)
    {
        bool is_unw = false;
        u32 len = ext_actual_len(exts[i].ee_len_, &is_unw);
        if (len > 0 && lblk >= exts[i].ee_block_ && (lblk - exts[i].ee_block_) < len)
        {
            *out_pblk = ext_leaf_pblk(&exts[i]) + (u64)(lblk - exts[i].ee_block_);
            if (out_unwritten)
                *out_unwritten = is_unw;
            break;
        }
        if (exts[i].ee_block_ > lblk)
            break;
    }
    if (is_blk_heap && blk_buf)
        mfree_kern(blk_buf);
    return 0;
}
int ext4__map_run_ro(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, u32 lblk, u32 max_blks, u64 *out_pblk, u32 *out_cnt, bool *out_unwritten)
{
    *out_pblk = 0;
    if (out_cnt)
        *out_cnt = 0;
    if (out_unwritten)
        *out_unwritten = false;
    if (!fs || !in || max_blks == 0)
        return -err_inval;
    if (max_blks > EXT4_EXT_MAX_LEN)
        max_blks = EXT4_EXT_MAX_LEN;
    u64 max_lblk_span = 0xFFFFFFFFULL - (u64)lblk + 1ULL;
    if ((u64)max_blks > max_lblk_span)
        max_blks = (u32)max_lblk_span;
    if (!(in->i_flags_ & EXT4_FL_EXTENTS))
    {
        int lrc = legacy_map_blk_ro(fs, in, lblk, out_pblk);
        if (lrc == 0 && out_cnt)
            *out_cnt = 1U;
        return lrc;
    }
    const struct ext4_extent_header *eh = (const struct ext4_extent_header *)in->i_block_;
    if (eh->eh_depth_ > 5U || !is_valid_ext_hdr(fs, eh, eh->eh_depth_, true))
        return -err_io;
    u8 *blk_buf = fs->ext_scratch_;
    bool is_blk_heap = false;
    u16 depth = eh->eh_depth_;
    u64 prev_pblk = 0;
    bool is_rightmost = true;
    while (depth > 0)
    {
        if (eh->eh_entries_ == 0)
        {
            if (is_blk_heap && blk_buf)
                mfree_kern(blk_buf);
            if (out_cnt)
                *out_cnt = is_rightmost ? max_blks : 1U;
            return 0;
        }
        const struct ext4_extent_idx *idxs = (const struct ext4_extent_idx *)(eh + 1);
        int chosen = -1;
        for (u16 i = 0; i < eh->eh_entries_; i++)
        {
            if (idxs[i].ei_block_ <= lblk)
                chosen = (int)i;
            else
                break;
        }
        if (chosen < 0)
        {
            u32 gap = idxs[0].ei_block_ - lblk;
            if (is_blk_heap && blk_buf)
                mfree_kern(blk_buf);
            if (out_cnt)
                *out_cnt = (gap > 0 && gap < max_blks) ? gap : max_blks;
            return 0;
        }
        if ((u16)chosen + 1U < eh->eh_entries_)
            is_rightmost = false;
        u64 child_pblk = ext_idx_leaf(&idxs[chosen]);
        if (child_pblk == 0 || child_pblk == prev_pblk)
        {
            if (is_blk_heap && blk_buf)
                mfree_kern(blk_buf);
            return -err_io;
        }
        if (!blk_buf)
        {
            blk_buf = (u8 *)malloc_kern(fs->blk_sz_);
            if (!blk_buf)
                return -err_nomem;
            is_blk_heap = true;
        }
        if (ext4__read_blk(fs, child_pblk, blk_buf) != 0)
        {
            if (is_blk_heap)
                mfree_kern(blk_buf);
            return -err_io;
        }
        if (!is_ext4_extent_blk_csum_ok(fs, ino, in->i_generation_, blk_buf))
        {
            if (is_blk_heap)
                mfree_kern(blk_buf);
            return -err_io;
        }
        eh = (const struct ext4_extent_header *)blk_buf;
        if (!is_valid_ext_hdr(fs, eh, (u16)(depth - 1U), false))
        {
            if (is_blk_heap)
                mfree_kern(blk_buf);
            return -err_io;
        }
        prev_pblk = child_pblk;
        depth--;
    }
    const struct ext4_extent *exts = (const struct ext4_extent *)(eh + 1);
    u32 run = is_rightmost ? max_blks : 1U;
    for (u16 i = 0; i < eh->eh_entries_; i++)
    {
        bool is_unw = false;
        u32 len = ext_actual_len(exts[i].ee_len_, &is_unw);
        if (len > 0 && lblk >= exts[i].ee_block_ && (lblk - exts[i].ee_block_) < len)
        {
            u32 off = lblk - exts[i].ee_block_;
            u64 pblk = ext_leaf_pblk(&exts[i]) + (u64)off;
            u32 avail = len - off;
            if (avail > max_blks)
                avail = max_blks;
            if (!is_unw)
            {
                if (pblk >= fs->blocks_count_)
                {
                    if (is_blk_heap && blk_buf)
                        mfree_kern(blk_buf);
                    return -err_io;
                }
                if ((u64)avail > fs->blocks_count_ - pblk)
                    avail = (u32)(fs->blocks_count_ - pblk);
            }
            *out_pblk = pblk;
            run = avail;
            if (out_unwritten)
                *out_unwritten = is_unw;
            break;
        }
        if (exts[i].ee_block_ > lblk)
        {
            u32 gap = exts[i].ee_block_ - lblk;
            run = (gap < max_blks) ? gap : max_blks;
            break;
        }
    }
    if (is_blk_heap && blk_buf)
        mfree_kern(blk_buf);
    if (out_cnt)
        *out_cnt = (run > 0) ? run : 1U;
    return 0;
}
struct ext4_path_lvl
{
    u64 pblk_;
    u8 *buf_;
    u16 idx_;
};
static void free_ext_path(struct ext4_path_lvl *path, int depth)
{
    for (int d = 0; d <= depth; d++)
    {
        if (path[d].buf_)
        {
            mfree_kern(path[d].buf_);
            path[d].buf_ = 0;
        }
    }
}
static int ext_grow_root(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 pref_grp)
{
    struct ext4_extent_header *root = (struct ext4_extent_header *)in->i_block_;
    if (root->eh_depth_ >= 5U || !is_valid_ext_hdr(fs, root, root->eh_depth_, true))
        return -err_io;
    u64 new_blk = ext4__alloc_blk(fs, pref_grp);
    if (!new_blk)
        return -err_nospc;
    u8 *buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!buf)
    {
        ext4__free_blk(fs, new_blk);
        return -err_nomem;
    }
    memset(buf, 0, fs->blk_sz_);
    struct ext4_extent_header *nh = (struct ext4_extent_header *)buf;
    nh->eh_magic_ = EXT4_EXT_MAGIC;
    nh->eh_entries_ = root->eh_entries_;
    nh->eh_max_ = ext_blk_max_entries(fs);
    nh->eh_depth_ = root->eh_depth_;
    nh->eh_generation_ = 0;
    u32 copy_bytes = (u32)root->eh_entries_ * 12U;
    memcpy(buf + sizeof(struct ext4_extent_header), (const u8 *)(root + 1), copy_bytes);
    u32 first_lblk = 0;
    if (root->eh_entries_ > 0)
        memcpy(&first_lblk, buf + sizeof(struct ext4_extent_header), 4U);
    ext4__extent_blk_csum_set(fs, ino, in->i_generation_, buf);
    if (ext4__write_blk(fs, new_blk, buf) != 0)
    {
        mfree_kern(buf);
        ext4__free_blk(fs, new_blk);
        return -err_io;
    }
    mfree_kern(buf);
    ext4__inode_add_blocks(fs, in, 1);
    memset(root + 1, 0, 48U);
    root->eh_entries_ = 1U;
    root->eh_max_ = 4U;
    root->eh_depth_++;
    struct ext4_extent_idx *ix = (struct ext4_extent_idx *)(root + 1);
    ix->ei_block_ = first_lblk;
    ext_idx_set_leaf(ix, new_blk);
    ix->ei_unused_ = 0;
    return 0;
}
static int ext_insert_idx_up(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, struct ext4_path_lvl *path, int lvl, u32 *io_key_lblk, u64 *io_child_pblk, u32 pref_grp)
{
    u32 key_lblk = *io_key_lblk;
    u64 child_pblk = *io_child_pblk;
    for (int d = lvl; d >= 0; d--)
    {
        struct ext4_extent_header *eh = (d == 0) ? (struct ext4_extent_header *)in->i_block_ : (struct ext4_extent_header *)path[d].buf_;
        if (!is_valid_ext_hdr(fs, eh, eh->eh_depth_, d == 0))
            return -err_io;
        struct ext4_extent_idx *idxs = (struct ext4_extent_idx *)(eh + 1);
        u16 pos = 0;
        while (pos < eh->eh_entries_ && idxs[pos].ei_block_ < key_lblk)
            pos++;
        if (eh->eh_entries_ < eh->eh_max_)
        {
            for (u16 j = eh->eh_entries_; j > pos; j--)
                idxs[j] = idxs[j - 1U];
            idxs[pos].ei_block_ = key_lblk;
            ext_idx_set_leaf(&idxs[pos], child_pblk);
            idxs[pos].ei_unused_ = 0;
            eh->eh_entries_++;
            if (d > 0)
            {
                ext4__extent_blk_csum_set(fs, ino, in->i_generation_, path[d].buf_);
                if (ext4__write_blk(fs, path[d].pblk_, path[d].buf_) != 0)
                    return -err_io;
            }
            return 0;
        }
        if (d == 0)
        {
            *io_key_lblk = key_lblk;
            *io_child_pblk = child_pblk;
            return -err_again;
        }
        u64 split_blk = ext4__alloc_blk(fs, pref_grp);
        if (!split_blk)
            return -err_nospc;
        u8 *rbuf = (u8 *)malloc_kern(fs->blk_sz_);
        if (!rbuf)
        {
            ext4__free_blk(fs, split_blk);
            return -err_nomem;
        }
        memset(rbuf, 0, fs->blk_sz_);
        u16 total = eh->eh_entries_;
        u16 mid = total / 2U;
        struct ext4_extent_header *rh = (struct ext4_extent_header *)rbuf;
        rh->eh_magic_ = EXT4_EXT_MAGIC;
        rh->eh_max_ = eh->eh_max_;
        rh->eh_depth_ = eh->eh_depth_;
        rh->eh_entries_ = (u16)(total - mid);
        struct ext4_extent_idx *ridxs = (struct ext4_extent_idx *)(rh + 1);
        memcpy(ridxs, &idxs[mid], (usize)rh->eh_entries_ * sizeof(struct ext4_extent_idx));
        eh->eh_entries_ = mid;
        if (pos <= mid)
        {
            for (u16 j = eh->eh_entries_; j > pos; j--)
                idxs[j] = idxs[j - 1U];
            idxs[pos].ei_block_ = key_lblk;
            ext_idx_set_leaf(&idxs[pos], child_pblk);
            idxs[pos].ei_unused_ = 0;
            eh->eh_entries_++;
        }
        else
        {
            u16 rpos = (u16)(pos - mid);
            for (u16 j = rh->eh_entries_; j > rpos; j--)
                ridxs[j] = ridxs[j - 1U];
            ridxs[rpos].ei_block_ = key_lblk;
            ext_idx_set_leaf(&ridxs[rpos], child_pblk);
            ridxs[rpos].ei_unused_ = 0;
            rh->eh_entries_++;
        }
        ext4__extent_blk_csum_set(fs, ino, in->i_generation_, path[d].buf_);
        ext4__extent_blk_csum_set(fs, ino, in->i_generation_, rbuf);
        if (ext4__write_blk(fs, path[d].pblk_, path[d].buf_) != 0 ||
            ext4__write_blk(fs, split_blk, rbuf) != 0)
        {
            mfree_kern(rbuf);
            ext4__free_blk(fs, split_blk);
            return -err_io;
        }
        key_lblk = ridxs[0].ei_block_;
        child_pblk = split_blk;
        mfree_kern(rbuf);
        ext4__inode_add_blocks(fs, in, 1);
    }
    return 0;
}
static int ext_walk_to_leaf(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 lblk, struct ext4_path_lvl *path, int *out_depth, struct ext4_extent_header **out_leaf)
{
    struct ext4_extent_header *root = (struct ext4_extent_header *)in->i_block_;
    if (root->eh_depth_ > 5U || !is_valid_ext_hdr(fs, root, root->eh_depth_, true))
        return -err_io;
    int depth = (int)root->eh_depth_;
    memset(path, 0, sizeof(struct ext4_path_lvl) * 6U);
    struct ext4_extent_header *eh = root;
    u64 prev_pblk = 0;
    for (int d = 0; d < depth; d++)
    {
        struct ext4_extent_idx *idxs = (struct ext4_extent_idx *)(eh + 1);
        if (eh->eh_entries_ == 0)
        {
            free_ext_path(path, depth);
            return -err_io;
        }
        u16 chosen = 0;
        for (u16 i = 0; i < eh->eh_entries_; i++)
        {
            if (idxs[i].ei_block_ <= lblk)
                chosen = i;
            else
                break;
        }
        path[d].idx_ = chosen;
        u64 next_pblk = ext_idx_leaf(&idxs[chosen]);
        if (next_pblk == 0 || next_pblk == prev_pblk)
        {
            free_ext_path(path, depth);
            return -err_io;
        }
        u8 *nbuf = (u8 *)malloc_kern(fs->blk_sz_);
        if (!nbuf)
        {
            free_ext_path(path, depth);
            return -err_nomem;
        }
        if (ext4__read_blk(fs, next_pblk, nbuf) != 0 ||
            !is_ext4_extent_blk_csum_ok(fs, ino, in->i_generation_, nbuf))
        {
            mfree_kern(nbuf);
            free_ext_path(path, depth);
            return -err_io;
        }
        path[d + 1].pblk_ = next_pblk;
        path[d + 1].buf_ = nbuf;
        eh = (struct ext4_extent_header *)nbuf;
        if (!is_valid_ext_hdr(fs, eh, (u16)(depth - d - 1), false))
        {
            free_ext_path(path, depth);
            return -err_io;
        }
        prev_pblk = next_pblk;
    }
    *out_depth = depth;
    *out_leaf = eh;
    return 0;
}
static int ext_insert_leaf_extent_ex(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 lblk, u64 pblk, u16 raw_len, u32 pref_grp)
{
    bool is_new_unw = false;
    u32 new_len = ext_actual_len(raw_len, &is_new_unw);
    if (new_len == 0)
        return -err_inval;
    for (int retry = 0; retry < 4; retry++)
    {
        struct ext4_path_lvl path[6];
        int depth = 0;
        struct ext4_extent_header *eh = 0;
        int wrc = ext_walk_to_leaf(fs, ino, in, lblk, path, &depth, &eh);
        if (wrc != 0)
            return wrc;
        struct ext4_extent *exts = (struct ext4_extent *)(eh + 1);
        u16 pos = 0;
        while (pos < eh->eh_entries_ && exts[pos].ee_block_ < lblk)
            pos++;
        if (pos > 0 && !is_new_unw)
        {
            struct ext4_extent *prev = &exts[pos - 1U];
            bool is_unw = false;
            u32 plen = ext_actual_len(prev->ee_len_, &is_unw);
            if (!is_unw && plen + new_len <= EXT4_EXT_MAX_LEN &&
                (u64)prev->ee_block_ + (u64)plen == (u64)lblk &&
                ext_leaf_pblk(prev) + (u64)plen == pblk)
            {
                prev->ee_len_ = (u16)(plen + new_len);
                if (depth > 0)
                {
                    ext4__extent_blk_csum_set(fs, ino, in->i_generation_, path[depth].buf_);
                    if (ext4__write_blk(fs, path[depth].pblk_, path[depth].buf_) != 0)
                    {
                        free_ext_path(path, depth);
                        return -err_io;
                    }
                }
                free_ext_path(path, depth);
                return 0;
            }
        }
        if (eh->eh_entries_ < eh->eh_max_)
        {
            for (u16 j = eh->eh_entries_; j > pos; j--)
                exts[j] = exts[j - 1U];
            exts[pos].ee_block_ = lblk;
            exts[pos].ee_len_ = raw_len;
            ext_leaf_set_pblk(&exts[pos], pblk);
            eh->eh_entries_++;
            if (pos == 0 && depth > 0)
            {
                for (int d = depth - 1; d >= 0; d--)
                {
                    struct ext4_extent_header *ph = (d == 0) ? (struct ext4_extent_header *)in->i_block_ : (struct ext4_extent_header *)path[d].buf_;
                    struct ext4_extent_idx *pi = (struct ext4_extent_idx *)(ph + 1);
                    if (lblk < pi[path[d].idx_].ei_block_)
                    {
                        pi[path[d].idx_].ei_block_ = lblk;
                        if (d > 0)
                        {
                            ext4__extent_blk_csum_set(fs, ino, in->i_generation_, path[d].buf_);
                            ext4__write_blk(fs, path[d].pblk_, path[d].buf_);
                        }
                    }
                    if (path[d].idx_ != 0)
                        break;
                }
            }
            if (depth > 0)
            {
                ext4__extent_blk_csum_set(fs, ino, in->i_generation_, path[depth].buf_);
                if (ext4__write_blk(fs, path[depth].pblk_, path[depth].buf_) != 0)
                {
                    free_ext_path(path, depth);
                    return -err_io;
                }
            }
            free_ext_path(path, depth);
            return 0;
        }
        if (depth == 0)
        {
            free_ext_path(path, depth);
            int gr = ext_grow_root(fs, ino, in, pref_grp);
            if (gr != 0)
                return gr;
            continue;
        }
        u64 split_blk = ext4__alloc_blk(fs, pref_grp);
        if (!split_blk)
        {
            free_ext_path(path, depth);
            return -err_nospc;
        }
        u8 *rbuf = (u8 *)malloc_kern(fs->blk_sz_);
        u8 *orig_leaf = (u8 *)malloc_kern(fs->blk_sz_);
        if (!rbuf || !orig_leaf)
        {
            if (rbuf)
                mfree_kern(rbuf);
            if (orig_leaf)
                mfree_kern(orig_leaf);
            ext4__free_blk(fs, split_blk);
            free_ext_path(path, depth);
            return -err_nomem;
        }
        memcpy(orig_leaf, path[depth].buf_, fs->blk_sz_);
        memset(rbuf, 0, fs->blk_sz_);
        u16 total = eh->eh_entries_;
        u16 mid = total / 2U;
        struct ext4_extent_header *rh = (struct ext4_extent_header *)rbuf;
        rh->eh_magic_ = EXT4_EXT_MAGIC;
        rh->eh_max_ = eh->eh_max_;
        rh->eh_depth_ = 0;
        rh->eh_entries_ = (u16)(total - mid);
        struct ext4_extent *rexts = (struct ext4_extent *)(rh + 1);
        memcpy(rexts, &exts[mid], (usize)rh->eh_entries_ * sizeof(struct ext4_extent));
        eh->eh_entries_ = mid;
        if (pos <= mid)
        {
            for (u16 j = eh->eh_entries_; j > pos; j--)
                exts[j] = exts[j - 1U];
            exts[pos].ee_block_ = lblk;
            exts[pos].ee_len_ = raw_len;
            ext_leaf_set_pblk(&exts[pos], pblk);
            eh->eh_entries_++;
        }
        else
        {
            u16 rpos = (u16)(pos - mid);
            for (u16 j = rh->eh_entries_; j > rpos; j--)
                rexts[j] = rexts[j - 1U];
            rexts[rpos].ee_block_ = lblk;
            rexts[rpos].ee_len_ = raw_len;
            ext_leaf_set_pblk(&rexts[rpos], pblk);
            rh->eh_entries_++;
        }
        ext4__extent_blk_csum_set(fs, ino, in->i_generation_, path[depth].buf_);
        ext4__extent_blk_csum_set(fs, ino, in->i_generation_, rbuf);
        if (ext4__write_blk(fs, split_blk, rbuf) != 0 || ext4__write_blk(fs, path[depth].pblk_, path[depth].buf_) != 0)
        {
            ext4__write_blk(fs, path[depth].pblk_, orig_leaf);
            mfree_kern(orig_leaf);
            mfree_kern(rbuf);
            ext4__free_blk(fs, split_blk);
            free_ext_path(path, depth);
            return -err_io;
        }
        u32 rkey = rexts[0].ee_block_;
        u64 rblk = split_blk;
        mfree_kern(rbuf);
        ext4__inode_add_blocks(fs, in, 1);
        int urc = ext_insert_idx_up(fs, ino, in, path, depth - 1, &rkey, &rblk, pref_grp);
        if (urc == -err_again)
        {
            int gr = ext_grow_root(fs, ino, in, pref_grp);
            if (gr != 0)
            {
                ext4__write_blk(fs, path[depth].pblk_, orig_leaf);
                mfree_kern(orig_leaf);
                ext4__free_blk(fs, split_blk);
                ext4__inode_add_blocks(fs, in, -1);
                free_ext_path(path, depth);
                return gr;
            }
            mfree_kern(orig_leaf);
            free_ext_path(path, depth);
            struct ext4_extent_header *nr = (struct ext4_extent_header *)in->i_block_;
            struct ext4_extent_idx *ni = (struct ext4_extent_idx *)(nr + 1);
            u16 ip = 0;
            while (ip < nr->eh_entries_ && ni[ip].ei_block_ < rkey)
                ip++;
            for (u16 j = nr->eh_entries_; j > ip; j--)
                ni[j] = ni[j - 1U];
            ni[ip].ei_block_ = rkey;
            ext_idx_set_leaf(&ni[ip], rblk);
            ni[ip].ei_unused_ = 0;
            nr->eh_entries_++;
            return 0;
        }
        if (urc != 0)
        {
            ext4__write_blk(fs, path[depth].pblk_, orig_leaf);
            ext4__free_blk(fs, split_blk);
            ext4__inode_add_blocks(fs, in, -1);
        }
        mfree_kern(orig_leaf);
        free_ext_path(path, depth);
        return urc;
    }
    return -err_nospc;
}
static int ext_convert_unwritten(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 lblk, u64 existing_pblk, u32 pref_grp)
{
    u8 *zbuf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!zbuf)
        return -err_nomem;
    memset(zbuf, 0, fs->blk_sz_);
    if (ext4__write_blk(fs, existing_pblk, zbuf) != 0)
    {
        mfree_kern(zbuf);
        return -err_io;
    }
    mfree_kern(zbuf);
    struct ext4_path_lvl path[6];
    int depth = 0;
    struct ext4_extent_header *eh = 0;
    int wrc = ext_walk_to_leaf(fs, ino, in, lblk, path, &depth, &eh);
    if (wrc != 0)
        return wrc;
    struct ext4_extent *exts = (struct ext4_extent *)(eh + 1);
    int hit = -1;
    u32 estart = 0;
    u32 elen = 0;
    u64 pstart = 0;
    for (u16 i = 0; i < eh->eh_entries_; i++)
    {
        bool is_unw = false;
        u32 len = ext_actual_len(exts[i].ee_len_, &is_unw);
        if (is_unw && len > 0 && lblk >= exts[i].ee_block_ && (lblk - exts[i].ee_block_) < len)
        {
            hit = (int)i;
            estart = exts[i].ee_block_;
            elen = len;
            pstart = ext_leaf_pblk(&exts[i]);
            break;
        }
    }
    if (hit < 0)
    {
        free_ext_path(path, depth);
        return -err_io;
    }
    u32 prefix = lblk - estart;
    u32 suffix = elen - prefix - 1U;
    if (elen == 1U)
    {
        exts[hit].ee_len_ = 1U;
    }
    else if (prefix == 0)
    {
        exts[hit].ee_block_ = estart + 1U;
        exts[hit].ee_len_ = (u16)(suffix + EXT4_EXT_MAX_LEN);
        ext_leaf_set_pblk(&exts[hit], pstart + 1ULL);
    }
    else
    {
        exts[hit].ee_len_ = (u16)(prefix + EXT4_EXT_MAX_LEN);
    }
    if (depth > 0)
    {
        ext4__extent_blk_csum_set(fs, ino, in->i_generation_, path[depth].buf_);
        if (ext4__write_blk(fs, path[depth].pblk_, path[depth].buf_) != 0)
        {
            free_ext_path(path, depth);
            return -err_io;
        }
    }
    free_ext_path(path, depth);
    if (elen == 1U)
        return 0;
    int irc = ext_insert_leaf_extent_ex(fs, ino, in, lblk, existing_pblk, 1U, pref_grp);
    if (irc != 0)
        return irc;
    if (prefix > 0 && suffix > 0)
    {
        u16 suf_raw = (u16)(suffix + EXT4_EXT_MAX_LEN);
        return ext_insert_leaf_extent_ex(fs, ino, in, lblk + 1U, existing_pblk + 1ULL, suf_raw, pref_grp);
    }
    return 0;
}
static int legacy_map_blk_alloc(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 lblk, u64 *out_pblk)
{
    u32 pref = (ino > 0) ? ((ino - 1U) / fs->sb_.s_inodes_per_group_) : 0U;
    if (lblk < 12U)
    {
        if (in->i_block_[lblk] == 0)
        {
            u64 b = ext4__alloc_blk(fs, pref);
            if (!b || b > 0xFFFFFFFFULL)
                return -err_nospc;
            in->i_block_[lblk] = (u32)b;
            ext4__inode_add_blocks(fs, in, 1);
        }
        *out_pblk = (u64)in->i_block_[lblk];
        return 0;
    }
    u32 ppb = fs->blk_sz_ / 4U;
    u32 rem = lblk - 12U;
    if (rem >= ppb)
        return -err_nospc;
    u8 *buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!buf)
        return -err_nomem;
    if (in->i_block_[12] == 0)
    {
        u64 ib = ext4__alloc_blk(fs, pref);
        if (!ib || ib > 0xFFFFFFFFULL)
        {
            mfree_kern(buf);
            return -err_nospc;
        }
        memset(buf, 0, fs->blk_sz_);
        ext4__write_blk(fs, ib, buf);
        in->i_block_[12] = (u32)ib;
        ext4__inode_add_blocks(fs, in, 1);
    }
    else if (ext4__read_blk(fs, (u64)in->i_block_[12], buf) != 0)
    {
        mfree_kern(buf);
        return -err_io;
    }
    u32 *ptrs = (u32 *)buf;
    if (ptrs[rem] == 0)
    {
        u64 db = ext4__alloc_blk(fs, pref);
        if (!db || db > 0xFFFFFFFFULL)
        {
            mfree_kern(buf);
            return -err_nospc;
        }
        ptrs[rem] = (u32)db;
        ext4__write_blk(fs, (u64)in->i_block_[12], buf);
        ext4__inode_add_blocks(fs, in, 1);
    }
    *out_pblk = (u64)ptrs[rem];
    mfree_kern(buf);
    return 0;
}
int ext4__map_blk_alloc(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 lblk, u64 *out_pblk)
{
    *out_pblk = 0;
    if (!(in->i_flags_ & EXT4_FL_EXTENTS))
        return legacy_map_blk_alloc(fs, ino, in, lblk, out_pblk);
    u64 existing = 0;
    bool is_unw = false;
    int rc = ext4__map_blk_ro(fs, ino, in, lblk, &existing, &is_unw);
    if (rc != 0)
        return rc;
    u32 pref = (ino > 0) ? ((ino - 1U) / fs->sb_.s_inodes_per_group_) : 0U;
    if (existing != 0)
    {
        if (!is_unw)
        {
            *out_pblk = existing;
            return 0;
        }
        rc = ext_convert_unwritten(fs, ino, in, lblk, existing, pref);
        if (rc != 0)
            return rc;
        *out_pblk = existing;
        return 0;
    }
    u64 pblk = ext4__alloc_blk(fs, pref);
    if (!pblk)
        return -err_nospc;
    u8 *zbuf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!zbuf)
    {
        ext4__free_blk(fs, pblk);
        return -err_nomem;
    }
    memset(zbuf, 0, fs->blk_sz_);
    if (ext4__write_blk(fs, pblk, zbuf) != 0)
    {
        mfree_kern(zbuf);
        ext4__free_blk(fs, pblk);
        return -err_io;
    }
    mfree_kern(zbuf);
    rc = ext_insert_leaf_extent_ex(fs, ino, in, lblk, pblk, 1U, pref);
    if (rc != 0)
    {
        ext4__free_blk(fs, pblk);
        return rc;
    }
    ext4__inode_add_blocks(fs, in, 1);
    *out_pblk = pblk;
    return 0;
}
int ext4__write_run_alloc(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 lblk, u32 want_blks, const u8 *data, u32 *out_done_blks)
{
    if (!fs || !in || !data || !out_done_blks || want_blks == 0)
        return -err_inval;
    *out_done_blks = 0;
    if (!(in->i_flags_ & EXT4_FL_EXTENTS))
    {
        u64 pblk = 0;
        int rc = ext4__map_blk_alloc(fs, ino, in, lblk, &pblk);
        if (rc != 0 || pblk == 0)
            return rc ? rc : -err_nospc;
        if (ext4__write_blk(fs, pblk, data) != 0)
            return -err_io;
        *out_done_blks = 1U;
        return 0;
    }
    u64 existing = 0;
    u32 run = 0;
    bool is_unw = false;
    int rc = ext4__map_run_ro(fs, ino, in, lblk, want_blks, &existing, &run, &is_unw);
    if (rc != 0)
        return rc;
    if (run == 0)
        run = 1U;
    if (existing != 0)
    {
        if (!is_unw)
        {
            if (ext4__write_blks(fs, existing, run, data) != 0)
                return -err_io;
            *out_done_blks = run;
            return 0;
        }
        u64 pblk = 0;
        rc = ext4__map_blk_alloc(fs, ino, in, lblk, &pblk);
        if (rc != 0 || pblk == 0)
            return rc ? rc : -err_nospc;
        if (ext4__write_blk(fs, pblk, data) != 0)
            return -err_io;
        *out_done_blks = 1U;
        return 0;
    }
    u32 pref = (ino > 0) ? ((ino - 1U) / fs->sb_.s_inodes_per_group_) : 0U;
    u32 got = 0;
    u64 pblk = ext4__alloc_blk_run(fs, pref, run, &got);
    if (!pblk || got == 0)
        return -err_nospc;
    // write data before publishing extent to avoid stale block exposure
    if (ext4__write_blks(fs, pblk, got, data) != 0)
    {
        for (u32 k = 0; k < got; k++)
            ext4__free_blk(fs, pblk + (u64)k);
        return -err_io;
    }
    rc = ext_insert_leaf_extent_ex(fs, ino, in, lblk, pblk, (u16)got, pref);
    if (rc != 0)
    {
        for (u32 k = 0; k < got; k++)
            ext4__free_blk(fs, pblk + (u64)k);
        return rc;
    }
    ext4__inode_add_blocks(fs, in, (i64)got);
    *out_done_blks = got;
    return 0;
}
static int ext_trunc_node(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, struct ext4_extent_header *eh, u64 node_pblk, u8 *node_buf, u16 exp_depth, bool is_root, u32 keep_blks)
{
    if (!is_valid_ext_hdr(fs, eh, exp_depth, is_root))
        return -err_io;
    bool is_dirty = false;
    if (exp_depth == 0)
    {
        struct ext4_extent *exts = (struct ext4_extent *)(eh + 1);
        u16 new_cnt = 0;
        for (u16 i = 0; i < eh->eh_entries_; i++)
        {
            bool is_unw = false;
            u32 elen = ext_actual_len(exts[i].ee_len_, &is_unw);
            u32 estart = exts[i].ee_block_;
            u64 pstart = ext_leaf_pblk(&exts[i]);
            if (estart >= keep_blks)
            {
                for (u32 k = 0; k < elen; k++)
                    ext4__free_blk(fs, pstart + (u64)k);
                ext4__inode_add_blocks(fs, in, -(i64)elen);
                is_dirty = true;
            }
            else if ((u64)estart + (u64)elen > (u64)keep_blks)
            {
                u32 keep = keep_blks - estart;
                u32 drop = elen - keep;
                for (u32 k = keep; k < elen; k++)
                    ext4__free_blk(fs, pstart + (u64)k);
                ext4__inode_add_blocks(fs, in, -(i64)drop);
                exts[i].ee_len_ = (u16)(keep + (is_unw ? EXT4_EXT_MAX_LEN : 0U));
                if (new_cnt != i)
                    exts[new_cnt] = exts[i];
                new_cnt++;
                is_dirty = true;
            }
            else
            {
                if (new_cnt != i)
                    exts[new_cnt] = exts[i];
                new_cnt++;
            }
        }
        eh->eh_entries_ = new_cnt;
    }
    else
    {
        struct ext4_extent_idx *idxs = (struct ext4_extent_idx *)(eh + 1);
        u8 *cbuf = (u8 *)malloc_kern(fs->blk_sz_);
        if (!cbuf)
            return -err_nomem;
        u16 new_cnt = 0;
        int ret = 0;
        for (u16 i = 0; i < eh->eh_entries_; i++)
        {
            u64 child_pblk = ext_idx_leaf(&idxs[i]);
            bool is_after = (idxs[i].ei_block_ >= keep_blks);
            bool has_overlap = is_after || (i + 1U == eh->eh_entries_) || (idxs[i + 1U].ei_block_ > keep_blks);
            if (!has_overlap)
            {
                if (new_cnt != i)
                    idxs[new_cnt] = idxs[i];
                new_cnt++;
                continue;
            }
            bool is_dup_child = false;
            for (u16 prev_i = 0; prev_i < i; prev_i++)
            {
                if (ext_idx_leaf(&idxs[prev_i]) == child_pblk)
                {
                    is_dup_child = true;
                    break;
                }
            }
            if (is_dup_child || child_pblk == 0 || child_pblk == node_pblk ||
                ext4__read_blk(fs, child_pblk, cbuf) != 0 ||
                !is_ext4_extent_blk_csum_ok(fs, ino, in->i_generation_, cbuf))
            {
                ret = -err_io;
                if (new_cnt != i)
                    idxs[new_cnt] = idxs[i];
                new_cnt++;
                continue;
            }
            struct ext4_extent_header *ch = (struct ext4_extent_header *)cbuf;
            int crc = ext_trunc_node(fs, ino, in, ch, child_pblk, cbuf, (u16)(exp_depth - 1U), false, keep_blks);
            if (crc != 0)
            {
                ret = crc;
                if (new_cnt != i)
                    idxs[new_cnt] = idxs[i];
                new_cnt++;
            }
            else if (ch->eh_entries_ == 0)
            {
                ext4__free_blk(fs, child_pblk);
                ext4__inode_add_blocks(fs, in, -1);
                is_dirty = true;
            }
            else
            {
                if (new_cnt != i)
                    idxs[new_cnt] = idxs[i];
                new_cnt++;
            }
        }
        eh->eh_entries_ = new_cnt;
        mfree_kern(cbuf);
        if (is_dirty && node_buf && node_pblk != 0 && eh->eh_entries_ > 0)
        {
            ext4__extent_blk_csum_set(fs, ino, in->i_generation_, node_buf);
            ext4__write_blk(fs, node_pblk, node_buf);
        }
        return ret;
    }
    if (is_dirty && node_buf && node_pblk != 0 && eh->eh_entries_ > 0)
    {
        ext4__extent_blk_csum_set(fs, ino, in->i_generation_, node_buf);
        ext4__write_blk(fs, node_pblk, node_buf);
    }
    return 0;
}
static void legacy_free_indir(struct ext4_fs_info *fs, struct ext4_inode *in, u32 blk, int level)
{
    if (!blk || level <= 0)
        return;
    u8 *buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!buf)
        return;
    if (ext4__read_blk(fs, (u64)blk, buf) == 0)
    {
        u32 ppb = fs->blk_sz_ / 4U;
        u32 *ptrs = (u32 *)buf;
        for (u32 i = 0; i < ppb; i++)
        {
            if (ptrs[i])
            {
                if (level == 1)
                {
                    ext4__free_blk(fs, (u64)ptrs[i]);
                    ext4__inode_add_blocks(fs, in, -1);
                }
                else
                {
                    legacy_free_indir(fs, in, ptrs[i], level - 1);
                }
            }
        }
    }
    mfree_kern(buf);
    ext4__free_blk(fs, (u64)blk);
    ext4__inode_add_blocks(fs, in, -1);
}
int ext4__trunc_blocks(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 keep_blks)
{
    if (!(in->i_flags_ & EXT4_FL_EXTENTS))
    {
        for (u32 i = keep_blks; i < 12U; i++)
        {
            if (in->i_block_[i])
            {
                ext4__free_blk(fs, (u64)in->i_block_[i]);
                in->i_block_[i] = 0;
                ext4__inode_add_blocks(fs, in, -1);
            }
        }
        if (keep_blks <= 12U)
        {
            if (in->i_block_[12])
            {
                legacy_free_indir(fs, in, in->i_block_[12], 1);
                in->i_block_[12] = 0;
            }
            if (in->i_block_[13])
            {
                legacy_free_indir(fs, in, in->i_block_[13], 2);
                in->i_block_[13] = 0;
            }
            if (in->i_block_[14])
            {
                legacy_free_indir(fs, in, in->i_block_[14], 3);
                in->i_block_[14] = 0;
            }
        }
        else if (in->i_block_[12])
        {
            u32 ppb = fs->blk_sz_ / 4U;
            u32 keep_ind = keep_blks - 12U;
            if (keep_ind < ppb)
            {
                u8 *buf = (u8 *)malloc_kern(fs->blk_sz_);
                if (buf && ext4__read_blk(fs, (u64)in->i_block_[12], buf) == 0)
                {
                    u32 *ptrs = (u32 *)buf;
                    bool is_chg = false;
                    for (u32 i = keep_ind; i < ppb; i++)
                    {
                        if (ptrs[i])
                        {
                            ext4__free_blk(fs, (u64)ptrs[i]);
                            ptrs[i] = 0;
                            ext4__inode_add_blocks(fs, in, -1);
                            is_chg = true;
                        }
                    }
                    if (is_chg)
                        ext4__write_blk(fs, (u64)in->i_block_[12], buf);
                }
                if (buf)
                    mfree_kern(buf);
                if (in->i_block_[13])
                {
                    legacy_free_indir(fs, in, in->i_block_[13], 2);
                    in->i_block_[13] = 0;
                }
                if (in->i_block_[14])
                {
                    legacy_free_indir(fs, in, in->i_block_[14], 3);
                    in->i_block_[14] = 0;
                }
            }
        }
        return 0;
    }
    struct ext4_extent_header *root = (struct ext4_extent_header *)in->i_block_;
    if (root->eh_depth_ > 5U)
        return -err_io;
    int rc = ext_trunc_node(fs, ino, in, root, 0, 0, root->eh_depth_, true, keep_blks);
    if (rc == 0 && root->eh_entries_ == 0)
    {
        root->eh_depth_ = 0;
        root->eh_max_ = 4U;
    }
    return rc;
}

// end
