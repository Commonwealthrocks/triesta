// ext4_jbd2.c
// last updated: 21/12/2026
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
#define JBD2_INCOMPAT_FAST_COMMIT 0x20U
#define JBD2_INCOMPAT_SUPPORTED (JBD2_INCOMPAT_REVOKE | JBD2_INCOMPAT_64BIT | JBD2_INCOMPAT_CSUM_V2 | JBD2_INCOMPAT_CSUM_V3)
#define JBD2_SB_CSUM_LEN 1024U
#define JBD2_REV_INIT_CAP 256
#define JBD2_REV_MAX_CAP 16384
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
static bool jbd_push_revoke(u64 **blks_p, u32 **seqs_p, int *cnt_p, int *cap_p, u64 blk, u32 seq)
{
    if (*cnt_p >= *cap_p)
    {
        int ncap = (*cap_p) * 2;
        if (ncap > JBD2_REV_MAX_CAP)
            return false;
        u64 *nb = (u64 *)malloc_kern((usize)ncap * sizeof(u64));
        u32 *ns = (u32 *)malloc_kern((usize)ncap * sizeof(u32));
        if (!nb || !ns)
        {
            if (nb)
                mfree_kern(nb);
            if (ns)
                mfree_kern(ns);
            return false;
        }
        memcpy(nb, *blks_p, (usize)(*cnt_p) * sizeof(u64));
        memcpy(ns, *seqs_p, (usize)(*cnt_p) * sizeof(u32));
        mfree_kern(*blks_p);
        mfree_kern(*seqs_p);
        *blks_p = nb;
        *seqs_p = ns;
        *cap_p = ncap;
    }
    (*blks_p)[*cnt_p] = blk;
    (*seqs_p)[*cnt_p] = seq;
    (*cnt_p)++;
    return true;
}
static u32 jbd_sb_csum(const u8 *sb_blk)
{
    u8 copy[JBD2_SB_CSUM_LEN];
    memcpy(copy, sb_blk, JBD2_SB_CSUM_LEN);
    struct jbd2_superblock *jsb = (struct jbd2_superblock *)copy;
    jsb->s_checksum_ = 0;
    return ext4__crc32c_raw(~0U, copy, JBD2_SB_CSUM_LEN);
}
static bool is_jbd_tail_csum_ok(u32 seed, const u8 *blk, u32 blk_sz)
{
    if (blk_sz < 16U)
        return false;
    u32 stored = 0;
    memcpy(&stored, blk + blk_sz - 4U, 4U);
    stored = jbd_be32(stored);
    u32 zero = 0;
    u32 c = ext4__crc32c_raw(seed, blk, blk_sz - 4U);
    c = ext4__crc32c_raw(c, &zero, 4U);
    return c == stored;
}
static bool is_jbd_commit_csum_ok(u32 seed, const u8 *blk, u32 blk_sz)
{
    if (blk_sz < 32U)
        return false;
    u32 stored = 0;
    memcpy(&stored, blk + 16U, 4U);
    stored = jbd_be32(stored);
    u8 zeros[16];
    memset(zeros, 0, sizeof(zeros));
    u32 c = ext4__crc32c_raw(seed, blk, 16U);
    c = ext4__crc32c_raw(c, zeros, 16U);
    if (blk_sz > 32U)
        c = ext4__crc32c_raw(c, blk + 32U, blk_sz - 32U);
    return c == stored;
}
static bool is_jbd_data_csum_ok(u32 seed, u32 seq, u32 incompat, const u8 *tag_p, const u8 *raw_data, u32 blk_sz, bool is_escaped)
{
    if (!(incompat & JBD2_INCOMPAT_CSUM_V3))
        return true;
    u32 stored = 0;
    memcpy(&stored, tag_p + 12U, 4U);
    stored = jbd_be32(stored);
    u32 seq_be = jbd_be32(seq);
    u32 base = ext4__crc32c_raw(seed, &seq_be, 4U);
    if (ext4__crc32c_raw(base, raw_data, blk_sz) == stored)
        return true;
    if (is_escaped && blk_sz >= 4U)
    {
        u32 magic_be = jbd_be32(JBD2_MAGIC);
        u32 c = ext4__crc32c_raw(base, &magic_be, 4U);
        c = ext4__crc32c_raw(c, raw_data + 4U, blk_sz - 4U);
        return c == stored;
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
    u64 j_ino_blks = ext4__inode_size(&jin) / (u64)fs->blk_sz_;
    if (j_ino_blks < 2ULL)
        return -err_inval;
    u8 *sb_blk = (u8 *)malloc_kern(fs->blk_sz_);
    u8 *cur_blk = (u8 *)malloc_kern(fs->blk_sz_);
    u8 *data_blk = (u8 *)malloc_kern(fs->blk_sz_);
    int rev_cap = JBD2_REV_INIT_CAP;
    u64 *rev_blks = (u64 *)malloc_kern((usize)rev_cap * sizeof(u64));
    u32 *rev_seqs = (u32 *)malloc_kern((usize)rev_cap * sizeof(u32));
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
    u32 sb_type = jbd_be32(jsb->s_header_.h_blocktype_);
    if (sb_type != JBD2_BLK_SB_V1 && sb_type != JBD2_BLK_SB_V2)
    {
        rc = -err_inval;
        goto done;
    }
    u32 j_blk_sz = jbd_be32(jsb->s_blocksize_);
    u32 j_maxlen = jbd_be32(jsb->s_maxlen_);
    u32 j_first = jbd_be32(jsb->s_first_);
    u32 j_seq = jbd_be32(jsb->s_sequence_);
    u32 j_start = jbd_be32(jsb->s_start_);
    u32 j_incompat = (sb_type == JBD2_BLK_SB_V2) ? jbd_be32(jsb->s_feature_incompat_) : 0U;
    if (j_incompat & ~JBD2_INCOMPAT_SUPPORTED)
    {
        rc = -err_opnotsupp;
        goto done;
    }
    if (j_incompat & (JBD2_INCOMPAT_CSUM_V2 | JBD2_INCOMPAT_CSUM_V3))
    {
        if (jbd_be32(jsb->s_checksum_) != jbd_sb_csum(sb_blk))
        {
            rc = -err_inval;
            goto done;
        }
    }
    if (j_blk_sz != fs->blk_sz_ || j_first == 0 || j_first >= j_maxlen ||
        (u64)j_maxlen > j_ino_blks || j_maxlen > 65536U)
    {
        rc = -err_inval;
        goto done;
    }
    if (j_start != 0 && (j_start < j_first || j_start >= j_maxlen))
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
    bool has_jcsum = (j_incompat & (JBD2_INCOMPAT_CSUM_V2 | JBD2_INCOMPAT_CSUM_V3)) != 0;
    u32 j_csum_seed = has_jcsum ? ext4__crc32c_raw(~0U, jsb->s_uuid_, 16U) : 0U;
    u32 scan_blk = j_start;
    u32 next_seq = j_seq;
    u32 last_good_seq = j_seq - 1U;
    bool has_committed = false;
    int rev_cnt = 0;
    u32 tag_sz = jbd_tag_size(j_incompat);
    u32 tail_reserve = has_jcsum ? 4U : 0U;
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
        if (has_jcsum)
        {
            if ((btype == JBD2_BLK_DESC || btype == JBD2_BLK_REVOKE) &&
                !is_jbd_tail_csum_ok(j_csum_seed, cur_blk, fs->blk_sz_))
                break;
            if (btype == JBD2_BLK_COMMIT && !is_jbd_commit_csum_ok(j_csum_seed, cur_blk, fs->blk_sz_))
                break;
        }
        scan_blk = jbd_wrap(scan_blk, j_first, j_maxlen);
        visited++;
        if (btype == JBD2_BLK_DESC)
        {
            u32 off = sizeof(struct jbd2_header);
            bool is_tx_ok = true;
            while (off + tag_sz <= fs->blk_sz_ - tail_reserve && visited < j_maxlen)
            {
                u64 target_blk = 0;
                u32 tflags = 0;
                const u8 *tag_p = cur_blk + off;
                jbd_parse_tag(tag_p, j_incompat, &target_blk, &tflags);
                off += tag_sz;
                if (!(tflags & JBD2_FLAG_SAME_UUID))
                    off += 16U;
                if (has_jcsum && (j_incompat & JBD2_INCOMPAT_CSUM_V3))
                {
                    if (jbd_read_jblk(fs, jino, &jin, scan_blk, data_blk) != 0 ||
                        !is_jbd_data_csum_ok(j_csum_seed, bseq, j_incompat, tag_p, data_blk, fs->blk_sz_, (tflags & JBD2_FLAG_ESCAPE) != 0))
                    {
                        is_tx_ok = false;
                        break;
                    }
                }
                scan_blk = jbd_wrap(scan_blk, j_first, j_maxlen);
                visited++;
                if (tflags & JBD2_FLAG_LAST_TAG)
                    break;
            }
            if (!is_tx_ok)
                break;
        }
        else if (btype == JBD2_BLK_REVOKE)
        {
            u32 rcount = 0;
            memcpy(&rcount, cur_blk + 12, 4);
            rcount = jbd_be32(rcount);
            if (rcount > fs->blk_sz_ - tail_reserve)
                rcount = fs->blk_sz_ - tail_reserve;
            u32 ent_sz = (j_incompat & JBD2_INCOMPAT_64BIT) ? 8U : 4U;
            for (u32 ro = 16U; ro + ent_sz <= rcount; ro += ent_sz)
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
                if (!jbd_push_revoke(&rev_blks, &rev_seqs, &rev_cnt, &rev_cap, rb, bseq))
                {
                    rc = -err_nomem;
                    goto done;
                }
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
                while (off + tag_sz <= fs->blk_sz_ - tail_reserve && visited < j_maxlen)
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
    // verify reloaded superblock before clearing journal
    u8 new_sb_buf[1024];
    if (bcache__read_sects(fs->drive_, 2, 2, new_sb_buf) != 0)
    {
        rc = -err_io;
        goto done;
    }
    const struct ext4_superblock *nsb = (const struct ext4_superblock *)new_sb_buf;
    u64 ntot = 0, nfree = 0;
    u32 nblk_sz = 0, nino_sz = 0, ndesc_sz = 0, nng = 0, nbgd = 0;
    if (!is_ext4_sb_valid(nsb, &ntot, &nfree, &nblk_sz, &nino_sz, &ndesc_sz, &nng, &nbgd) ||
        nblk_sz != fs->blk_sz_ || nino_sz != fs->inode_sz_ ||
        ndesc_sz != fs->desc_sz_ || nng != fs->num_groups_ || nbgd != fs->bgd_blocks_cnt_)
    {
        rc = -err_inval;
        goto done;
    }
    jsb->s_start_ = 0;
    jsb->s_sequence_ = jbd_be32(has_committed ? (last_good_seq + 1U) : j_seq);
    if (j_incompat & (JBD2_INCOMPAT_CSUM_V2 | JBD2_INCOMPAT_CSUM_V3))
        jsb->s_checksum_ = jbd_be32(jbd_sb_csum(sb_blk));
    u64 jsb_pblk = 0;
    bool is_unw = false;
    if (ext4__map_blk_ro(fs, jino, &jin, 0, &jsb_pblk, &is_unw) == 0 && jsb_pblk != 0)
        ext4__write_blk(fs, jsb_pblk, sb_blk);
    memcpy(&fs->sb_, nsb, sizeof(struct ext4_superblock));
    fs->blocks_count_ = ntot;
    fs->free_blocks_count_ = nfree;
    fs->has_csum_ = (fs->sb_.s_feature_ro_compat_ & EXT4_RO_COMPAT_METADATA_CSUM) != 0;
    if (fs->has_csum_)
    {
        if (fs->sb_.s_feature_incompat_ & EXT4_INCOMPAT_CSUM_SEED)
            fs->csum_seed_ = fs->sb_.s_checksum_seed_;
        else
            fs->csum_seed_ = ext4__crc32c_raw(~0U, fs->sb_.s_uuid_, 16U);
    }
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
