// ext4_jbd2.c
// last updated: 14/12/2026
#include "ext4_internal.h"
#include "posix/errno.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "mm/heap.h"
#define JBD2_MAGIC 0xC03B3998U
#define JBD2_BLK_DESC 1U
#define JBD2_BLK_COMMIT 2U
#define JBD2_BLK_SB_V1 3U
#define JBD2_BLK_SB_V2 4U
#define JBD2_BLK_REVOKE 5U
#define JBD2_FLAG_ESCAPE 1U
#define JBD2_FLAG_SAME_UUID 2U
#define JBD2_FLAG_LAST_TAG 8U
#define JBD2_INCOMPAT_REVOKE 0x01U
#define JBD2_INCOMPAT_64BIT 0x02U
#define JBD2_INCOMPAT_CSUM_V2 0x08U
#define JBD2_INCOMPAT_CSUM_V3 0x10U
#define JBD2_MAX_REVOKES 512
struct jbd2_header
{
    u32 h_magic_;
    u32 h_blocktype_;
    u32 h_sequence_;
} __attribute__((packed));
struct jbd2_superblock
{
    struct jbd2_header s_header_;
    u32 s_blocksize_;
    u32 s_maxlen_;
    u32 s_first_;
    u32 s_sequence_;
    u32 s_start_;
    u32 s_errno_;
    u32 s_feature_compat_;
    u32 s_feature_incompat_;
    u32 s_feature_ro_compat_;
    u8 s_uuid_[16];
    u32 s_nr_users_;
    u32 s_dynsuper_;
    u32 s_max_transaction_;
    u32 s_max_trans_data_;
    u8 s_checksum_type_;
    u8 s_padding2_[3];
    u32 s_padding_[42];
    u32 s_checksum_;
} __attribute__((packed));
static inline u32 jbd_be32(u32 v)
{
    return ((v & 0x000000FFU) << 24) | ((v & 0x0000FF00U) << 8) |
           ((v & 0x00FF0000U) >> 8) | ((v & 0xFF000000U) >> 24);
}
static inline u64 jbd_be64(u64 v)
{
    return ((u64)jbd_be32((u32)(v & 0xFFFFFFFFULL)) << 32) |
           (u64)jbd_be32((u32)(v >> 32));
}
static u32 jbd_wrap(u32 blk, u32 first, u32 maxlen)
{
    blk++;
    if (blk >= maxlen)
        blk = first;
    return blk;
}
static int jbd_read_jblk(struct ext4_fs_info *fs, u32 jino, const struct ext4_inode *jin, u32 jblk, u8 *buf)
{
    u64 pblk = 0;
    bool is_unw = false;
    if (ext4__map_blk_ro(fs, jino, jin, jblk, &pblk, &is_unw) != 0 || pblk == 0)
        return -err_io;
    if (is_unw)
    {
        memset(buf, 0, fs->blk_sz_);
        return 0;
    }
    return ext4__read_blk(fs, pblk, buf);
}
static bool is_jbd_revoked(u64 blk, const u64 *rev_blks, const u32 *rev_seqs, int rev_cnt, u32 tx_seq)
{
    for (int i = 0; i < rev_cnt; i++)
    {
        if (rev_blks[i] == blk && (i32)(rev_seqs[i] - tx_seq) >= 0)
            return true;
    }
    return false;
}
static u32 jbd_tag_size(u32 incompat)
{
    if (incompat & JBD2_INCOMPAT_CSUM_V3)
        return 16U;
    if (incompat & JBD2_INCOMPAT_64BIT)
        return 12U;
    return 8U;
}
static void jbd_parse_tag(const u8 *p, u32 incompat, u64 *out_blk, u32 *out_flags)
{
    if (incompat & JBD2_INCOMPAT_CSUM_V3)
    {
        u32 lo = 0, fl = 0, hi = 0;
        memcpy(&lo, p, 4);
        memcpy(&fl, p + 4, 4);
        memcpy(&hi, p + 8, 4);
        *out_blk = (u64)jbd_be32(lo) | ((u64)jbd_be32(hi) << 32);
        *out_flags = jbd_be32(fl);
    }
    else if (incompat & JBD2_INCOMPAT_64BIT)
    {
        u32 lo = 0, hi = 0;
        u16 fl = 0;
        memcpy(&lo, p, 4);
        memcpy(&fl, p + 6, 2);
        memcpy(&hi, p + 8, 4);
        *out_blk = (u64)jbd_be32(lo) | ((u64)jbd_be32(hi) << 32);
        *out_flags = (u32)(((fl & 0xFFU) << 8) | ((fl >> 8) & 0xFFU));
    }
    else
    {
        u32 lo = 0;
        u16 fl = 0;
        memcpy(&lo, p, 4);
        memcpy(&fl, p + 6, 2);
        *out_blk = (u64)jbd_be32(lo);
        *out_flags = (u32)(((fl & 0xFFU) << 8) | ((fl >> 8) & 0xFFU));
    }
}
int ext4__jbd2_recover(struct ext4_fs_info *fs)
{
    if (!(fs->sb_.s_feature_compat_ & EXT4_COMPAT_HAS_JOURNAL))
        return 0;
    if (!(fs->sb_.s_feature_incompat_ & EXT4_INCOMPAT_RECOVER))
        return 0;
    u32 jino = fs->sb_.s_journal_inum_ ? fs->sb_.s_journal_inum_ : 8U;
    struct ext4_inode jin;
    if (ext4__read_inode(fs, jino, &jin) != 0)
        return -err_io;
    u8 *sb_blk = (u8 *)malloc_kern(fs->blk_sz_);
    u8 *cur_blk = (u8 *)malloc_kern(fs->blk_sz_);
    u8 *data_blk = (u8 *)malloc_kern(fs->blk_sz_);
    u64 *rev_blks = (u64 *)malloc_kern(sizeof(u64) * JBD2_MAX_REVOKES);
    u32 *rev_seqs = (u32 *)malloc_kern(sizeof(u32) * JBD2_MAX_REVOKES);
    if (!sb_blk || !cur_blk || !data_blk || !rev_blks || !rev_seqs)
    {
        if (sb_blk)
            mfree_kern(sb_blk);
        if (cur_blk)
            mfree_kern(cur_blk);
        if (data_blk)
            mfree_kern(data_blk);
        if (rev_blks)
            mfree_kern(rev_blks);
        if (rev_seqs)
            mfree_kern(rev_seqs);
        return -err_nomem;
    }
    int rc = 0;
    if (jbd_read_jblk(fs, jino, &jin, 0, sb_blk) != 0)
    {
        rc = -err_io;
        goto done;
    }
    struct jbd2_superblock *jsb = (struct jbd2_superblock *)sb_blk;
    if (jbd_be32(jsb->s_header_.h_magic_) != JBD2_MAGIC)
    {
        rc = -err_inval;
        goto done;
    }
    u32 j_blk_sz = jbd_be32(jsb->s_blocksize_);
    u32 j_maxlen = jbd_be32(jsb->s_maxlen_);
    u32 j_first = jbd_be32(jsb->s_first_);
    u32 j_seq = jbd_be32(jsb->s_sequence_);
    u32 j_start = jbd_be32(jsb->s_start_);
    u32 j_incompat = jbd_be32(jsb->s_feature_incompat_);
    if (j_blk_sz != fs->blk_sz_ || j_first == 0 || j_first >= j_maxlen)
    {
        rc = -err_inval;
        goto done;
    }
    if (j_start == 0)
    {
        fs->sb_.s_feature_incompat_ &= ~EXT4_INCOMPAT_RECOVER;
        fs->is_sb_dirty_ = true;
        goto done;
    }
    u32 scan_blk = j_start;
    u32 next_seq = j_seq;
    u32 last_good_seq = j_seq - 1U;
    bool has_committed = false;
    int rev_cnt = 0;
    u32 tag_sz = jbd_tag_size(j_incompat);
    u32 tail_reserve = (j_incompat & (JBD2_INCOMPAT_CSUM_V2 | JBD2_INCOMPAT_CSUM_V3)) ? 4U : 0U;
    u32 visited = 0;
    while (visited < j_maxlen)
    {
        if (jbd_read_jblk(fs, jino, &jin, scan_blk, cur_blk) != 0)
            break;
        struct jbd2_header *hdr = (struct jbd2_header *)cur_blk;
        if (jbd_be32(hdr->h_magic_) != JBD2_MAGIC)
            break;
        u32 btype = jbd_be32(hdr->h_blocktype_);
        u32 bseq = jbd_be32(hdr->h_sequence_);
        if (bseq != next_seq)
            break;
        scan_blk = jbd_wrap(scan_blk, j_first, j_maxlen);
        visited++;
        if (btype == JBD2_BLK_DESC)
        {
            u32 off = sizeof(struct jbd2_header);
            while (off + tag_sz <= fs->blk_sz_ - tail_reserve)
            {
                u64 target_blk = 0;
                u32 tflags = 0;
                jbd_parse_tag(cur_blk + off, j_incompat, &target_blk, &tflags);
                off += tag_sz;
                if (!(tflags & JBD2_FLAG_SAME_UUID))
                    off += 16U;
                scan_blk = jbd_wrap(scan_blk, j_first, j_maxlen);
                visited++;
                if (tflags & JBD2_FLAG_LAST_TAG)
                    break;
            }
        }
        else if (btype == JBD2_BLK_REVOKE)
        {
            u32 rcount = 0;
            memcpy(&rcount, cur_blk + 12, 4);
            rcount = jbd_be32(rcount);
            if (rcount > fs->blk_sz_)
                rcount = fs->blk_sz_;
            u32 ent_sz = (j_incompat & JBD2_INCOMPAT_64BIT) ? 8U : 4U;
            for (u32 ro = 16U; ro + ent_sz <= rcount && rev_cnt < JBD2_MAX_REVOKES; ro += ent_sz)
            {
                u64 rb = 0;
                if (ent_sz == 8U)
                {
                    u64 raw64 = 0;
                    memcpy(&raw64, cur_blk + ro, 8);
                    rb = jbd_be64(raw64);
                }
                else
                {
                    u32 raw32 = 0;
                    memcpy(&raw32, cur_blk + ro, 4);
                    rb = (u64)jbd_be32(raw32);
                }
                rev_blks[rev_cnt] = rb;
                rev_seqs[rev_cnt] = bseq;
                rev_cnt++;
            }
        }
        else if (btype == JBD2_BLK_COMMIT)
        {
            last_good_seq = bseq;
            has_committed = true;
            next_seq++;
        }
        else
        {
            break;
        }
    }
    u32 replayed = 0;
    if (has_committed)
    {
        u32 play_blk = j_start;
        u32 play_seq = j_seq;
        visited = 0;
        while (visited < j_maxlen && (i32)(play_seq - last_good_seq) <= 0)
        {
            if (jbd_read_jblk(fs, jino, &jin, play_blk, cur_blk) != 0)
                break;
            struct jbd2_header *hdr = (struct jbd2_header *)cur_blk;
            if (jbd_be32(hdr->h_magic_) != JBD2_MAGIC)
                break;
            u32 btype = jbd_be32(hdr->h_blocktype_);
            u32 bseq = jbd_be32(hdr->h_sequence_);
            if (bseq != play_seq)
                break;
            play_blk = jbd_wrap(play_blk, j_first, j_maxlen);
            visited++;
            if (btype == JBD2_BLK_DESC)
            {
                u32 off = sizeof(struct jbd2_header);
                while (off + tag_sz <= fs->blk_sz_ - tail_reserve)
                {
                    u64 target_blk = 0;
                    u32 tflags = 0;
                    jbd_parse_tag(cur_blk + off, j_incompat, &target_blk, &tflags);
                    off += tag_sz;
                    if (!(tflags & JBD2_FLAG_SAME_UUID))
                        off += 16U;
                    if (jbd_read_jblk(fs, jino, &jin, play_blk, data_blk) == 0 &&
                        target_blk < fs->blocks_count_ &&
                        !is_jbd_revoked(target_blk, rev_blks, rev_seqs, rev_cnt, bseq))
                    {
                        if (tflags & JBD2_FLAG_ESCAPE)
                        {
                            u32 magic_be = jbd_be32(JBD2_MAGIC);
                            memcpy(data_blk, &magic_be, 4);
                        }
                        ext4__write_blk(fs, target_blk, data_blk);
                        replayed++;
                    }
                    play_blk = jbd_wrap(play_blk, j_first, j_maxlen);
                    visited++;
                    if (tflags & JBD2_FLAG_LAST_TAG)
                        break;
                }
            }
            else if (btype == JBD2_BLK_COMMIT)
            {
                play_seq++;
            }
        }
    }
    bcache__flush_drive(fs->drive_);
    jsb->s_start_ = 0;
    jsb->s_sequence_ = jbd_be32(has_committed ? (last_good_seq + 1U) : j_seq);
    if (j_incompat & (JBD2_INCOMPAT_CSUM_V2 | JBD2_INCOMPAT_CSUM_V3))
    {
        jsb->s_checksum_ = 0;
        u32 jcsum = ext4__crc32c_raw(~0U, sb_blk, fs->blk_sz_);
        jsb->s_checksum_ = jbd_be32(jcsum);
    }
    u64 jsb_pblk = 0;
    bool is_unw = false;
    if (ext4__map_blk_ro(fs, jino, &jin, 0, &jsb_pblk, &is_unw) == 0 && jsb_pblk != 0)
        ext4__write_blk(fs, jsb_pblk, sb_blk);
    u8 new_sb[1024];
    if (bcache__read_sects(fs->drive_, 2, 2, new_sb) == 0)
        memcpy(&fs->sb_, new_sb, sizeof(struct ext4_superblock));
    fs->sb_.s_feature_incompat_ &= ~EXT4_INCOMPAT_RECOVER;
    fs->is_sb_dirty_ = true;
    serial__puts("ext4: jbd2 recovered ");
    serial__put_dec(replayed);
    serial__puts(" journal blocks\n");
done:
    mfree_kern(sb_blk);
    mfree_kern(cur_blk);
    mfree_kern(data_blk);
    mfree_kern(rev_blks);
    mfree_kern(rev_seqs);
    return rc;
}

// end