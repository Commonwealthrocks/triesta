// ext4_crc32c.c
// last updated: 15/12/2026
#include "ext4_internal.h"
#include "dlib/string.h"
static u32 crc32c_tbl__[256];
static bool has_crc32c_tbl__ = false;
static void init_crc32c_tbl(void)
{
    if (has_crc32c_tbl__)
        return;
    for (u32 i = 0; i < 256U; i++)
    {
        u32 c = i;
        for (int b = 0; b < 8; b++)
        {
            if (c & 1U)
                c = (c >> 1) ^ 0x82F63B78U;
            else
                c >>= 1;
        }
        crc32c_tbl__[i] = c;
    }
    has_crc32c_tbl__ = true;
}
u32 ext4__crc32c_raw(u32 crc, const void *buf, usize len)
{
    if (!has_crc32c_tbl__)
        init_crc32c_tbl();
    const u8 *p = (const u8 *)buf;
    for (usize i = 0; i < len; i++)
        crc = (crc >> 8) ^ crc32c_tbl__[(crc ^ p[i]) & 0xFFU];
    return crc;
}
static u16 crc16_ibm(u16 crc, const void *buf, usize len)
{
    const u8 *p = (const u8 *)buf;
    for (usize i = 0; i < len; i++)
    {
        crc ^= (u16)p[i];
        for (int b = 0; b < 8; b++)
        {
            if (crc & 1U)
                crc = (u16)((crc >> 1) ^ 0xA001U);
            else
                crc = (u16)(crc >> 1);
        }
    }
    return crc;
}
u32 ext4__crc32c_ino_seed(const struct ext4_fs_info *fs, u32 ino, u32 gen)
{
    u32 c = ext4__crc32c_raw(fs->csum_seed_, &ino, sizeof(ino));
    return ext4__crc32c_raw(c, &gen, sizeof(gen));
}
u32 ext4__sb_csum(const struct ext4_superblock *sb)
{
    return ext4__crc32c_raw(~0U, sb, 0x3FCU);
}
u16 ext4__bgd_csum(const struct ext4_fs_info *fs, u32 grp, const u8 *bgd_bytes)
{
    if (fs->has_csum_)
    {
        u32 c = ext4__crc32c_raw(fs->csum_seed_, &grp, sizeof(grp));
        u32 csum_off = 30U;
        u16 zero = 0;
        c = ext4__crc32c_raw(c, bgd_bytes, csum_off);
        c = ext4__crc32c_raw(c, &zero, sizeof(zero));
        if (fs->desc_sz_ > csum_off + 2U)
            c = ext4__crc32c_raw(c, bgd_bytes + csum_off + 2U, fs->desc_sz_ - (csum_off + 2U));
        return (u16)(c & 0xFFFFU);
    }
    if (fs->has_gdt_csum_)
    {
        u16 c = crc16_ibm(0xFFFFU, fs->sb_.s_uuid_, 16);
        c = crc16_ibm(c, &grp, sizeof(grp));
        c = crc16_ibm(c, bgd_bytes, 30U);
        if (fs->desc_sz_ > 32U)
            c = crc16_ibm(c, bgd_bytes + 32U, fs->desc_sz_ - 32U);
        return c;
    }
    return 0;
}
u32 ext4__bitmap_csum(const struct ext4_fs_info *fs, const u8 *bmp, u32 bytes)
{
    if (!fs->has_csum_)
        return 0;
    return ext4__crc32c_raw(fs->csum_seed_, bmp, bytes);
}
bool is_ext4_bmp_csum_ok(struct ext4_fs_info *fs, u32 grp, bool is_ino, const u8 *bmp, u32 bytes)
{
    if (!fs || !fs->has_csum_)
        return true;
    const struct ext4_bgd *b = (const struct ext4_bgd *)ext4__bgd_ptr(fs, grp);
    if (!b)
        return false;
    u32 want = ext4__bitmap_csum(fs, bmp, bytes);
    if (is_ino)
    {
        u32 stored = (u32)b->bg_inode_bitmap_csum_lo_;
        if (fs->desc_sz_ >= 64U)
            stored |= ((u32)b->bg_inode_bitmap_csum_hi_ << 16);
        else
            want &= 0xFFFFU;
        return stored == want;
    }
    u32 stored = (u32)b->bg_block_bitmap_csum_lo_;
    if (fs->desc_sz_ >= 64U)
        stored |= ((u32)b->bg_block_bitmap_csum_hi_ << 16);
    else
        want &= 0xFFFFU;
    return stored == want;
}
u32 ext4__inode_csum(const struct ext4_fs_info *fs, u32 ino, const u8 *raw, u32 raw_len)
{
    if (!fs->has_csum_ || raw_len < 128U)
        return 0;
    const struct ext4_inode *in = (const struct ext4_inode *)raw;
    u32 c = ext4__crc32c_ino_seed(fs, ino, in->i_generation_);
    u16 zero = 0;
    c = ext4__crc32c_raw(c, raw, 0x7CU);
    c = ext4__crc32c_raw(c, &zero, 2U);
    c = ext4__crc32c_raw(c, raw + 0x7EU, 2U);
    if (raw_len > 128U)
    {
        u16 extra_sz = 0;
        memcpy(&extra_sz, raw + 128U, sizeof(extra_sz));
        if (extra_sz >= 4U && raw_len >= 132U)
        {
            c = ext4__crc32c_raw(c, raw + 128U, 2U);
            c = ext4__crc32c_raw(c, &zero, 2U);
            if (raw_len > 132U)
                c = ext4__crc32c_raw(c, raw + 132U, raw_len - 132U);
        }
        else
        {
            c = ext4__crc32c_raw(c, raw + 128U, raw_len - 128U);
        }
    }
    return c;
}
bool is_ext4_inode_csum_ok(const struct ext4_fs_info *fs, u32 ino, const u8 *raw, u32 raw_len)
{
    if (!fs || !fs->has_csum_ || raw_len < 128U)
        return true;
    const struct ext4_inode *in = (const struct ext4_inode *)raw;
    if (in->i_mode_ == 0 && in->i_links_count_ == 0)
        return true;
    u32 want = ext4__inode_csum(fs, ino, raw, raw_len);
    u32 stored = (u32)in->i_checksum_lo_;
    if (raw_len >= 132U)
    {
        u16 extra_sz = 0;
        memcpy(&extra_sz, raw + 128U, sizeof(extra_sz));
        if (extra_sz >= 4U)
            stored |= ((u32)in->i_checksum_hi_ << 16);
        else
            want &= 0xFFFFU;
    }
    else
    {
        want &= 0xFFFFU;
    }
    return stored == want;
}
void ext4__extent_blk_csum_set(const struct ext4_fs_info *fs, u32 ino, u32 gen, u8 *blk)
{
    if (!fs->has_csum_ || fs->blk_sz_ < 16U)
        return;
    u32 seed = ext4__crc32c_ino_seed(fs, ino, gen);
    u32 c = ext4__crc32c_raw(seed, blk, fs->blk_sz_ - 4U);
    struct ext4_extent_tail *tail = (struct ext4_extent_tail *)(blk + fs->blk_sz_ - 4U);
    tail->et_checksum_ = c;
}
bool is_ext4_extent_blk_csum_ok(const struct ext4_fs_info *fs, u32 ino, u32 gen, const u8 *blk)
{
    if (!fs->has_csum_ || fs->blk_sz_ < 16U)
        return true;
    u32 seed = ext4__crc32c_ino_seed(fs, ino, gen);
    u32 c = ext4__crc32c_raw(seed, blk, fs->blk_sz_ - 4U);
    const struct ext4_extent_tail *tail = (const struct ext4_extent_tail *)(blk + fs->blk_sz_ - 4U);
    return tail->et_checksum_ == c;
}
void ext4__dir_blk_csum_set(const struct ext4_fs_info *fs, u32 ino, u32 gen, u8 *blk)
{
    if (!fs->has_csum_ || fs->blk_sz_ < 24U)
        return;
    struct ext4_dir_entry_tail *tail = (struct ext4_dir_entry_tail *)(blk + fs->blk_sz_ - sizeof(struct ext4_dir_entry_tail));
    tail->det_reserved_zero1_ = 0;
    tail->det_rec_len_ = (u16)sizeof(struct ext4_dir_entry_tail);
    tail->det_reserved_zero2_ = 0;
    tail->det_reserved_ft_ = (u8)EXT4_FT_DIR_CSUM;
    u32 seed = ext4__crc32c_ino_seed(fs, ino, gen);
    tail->det_checksum_ = ext4__crc32c_raw(seed, blk, fs->blk_sz_ - sizeof(struct ext4_dir_entry_tail));
}
bool is_ext4_dir_blk_csum_ok(const struct ext4_fs_info *fs, u32 ino, u32 gen, const u8 *blk)
{
    if (!fs->has_csum_ || fs->blk_sz_ < 24U)
        return true;
    const struct ext4_dir_entry_tail *tail = (const struct ext4_dir_entry_tail *)(blk + fs->blk_sz_ - sizeof(struct ext4_dir_entry_tail));
    if (tail->det_reserved_zero1_ != 0 || tail->det_rec_len_ != sizeof(struct ext4_dir_entry_tail) || tail->det_reserved_zero2_ != 0 || tail->det_reserved_ft_ != (u8)EXT4_FT_DIR_CSUM)
        return false;
    u32 seed = ext4__crc32c_ino_seed(fs, ino, gen);
    u32 c = ext4__crc32c_raw(seed, blk, fs->blk_sz_ - sizeof(struct ext4_dir_entry_tail));
    return tail->det_checksum_ == c;
}

// end