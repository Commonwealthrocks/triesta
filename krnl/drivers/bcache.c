// bcache.c
// last updated: 26/12/2026
#include "bcache.h"
#include "blkdev.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "mm/pmm.h"
#include "core/lock.h"
#include "core/wait.h"
#include "posix/errno.h"
#define SECTOR_SIZE 512
#define BLOCK_SECTORS 8
#define BCACHE_HASH_BUCKETS 8192
#define BCACHE_MIN_BLOCKS 256
#define BCACHE_MAX_BLOCKS 32768
#define BCACHE_READAHEAD_BLOCKS 16
#define BCACHE_FLUSH_RUN_BLOCKS 16
#define BCACHE_FLUSH_BATCH 256
struct bcache_block
{
    int drive_;
    u64 base_lba_;
    u8 valid_mask_;
    u8 dirty_mask_;
    bool is_on_dirty_;
    u8 *data_;
    struct bcache_block *hash_next_;
    struct bcache_block *lru_prev_;
    struct bcache_block *lru_next_;
    struct bcache_block *dirty_prev_;
    struct bcache_block *dirty_next_;
};
static struct kmutex bcache_lock__ = KMUTEX_INIT;
static struct bcache_block *hash_tbl__[BCACHE_HASH_BUCKETS];
static struct bcache_block *lru_head__ = 0;
static struct bcache_block *lru_tail__ = 0;
static struct bcache_block *dirty_head__ = 0;
static struct bcache_block *dirty_tail__ = 0;
static int blk_cnt__ = 0;
static bool is_bcache_init__ = false;
static int last_drive__ = -1;
static u64 last_next_lba__ = ~0ULL;
static u32 seq_hits__ = 0;
static u8 *bcache_dma_buf__ = 0;
static bool bcache_dma_busy__ = false;
static u64 bcache_write_gen__ = 0;
static u8 *bcache_flush_buf__ = 0;
static struct bcache_block *bcache_flush_batch__[BCACHE_FLUSH_BATCH];
static inline u32 bcache__hash(int drive, u64 base_lba)
{
    u32 h = (u32)(base_lba >> 3) ^ ((u32)drive * 0x9E3779B9U);
    return (h * 0x9E3779B9U) & (BCACHE_HASH_BUCKETS - 1U);
}
static u64 bcache__fetch_free_mem(void)
{
    u64 tot = pmm__fetch_total_pages();
    u64 used = pmm__fetch_used_pages();
    return (tot > used ? tot - used : 0) * PAGE_SIZE;
}
static int bcache__fetch_cap(void)
{
    u64 total_mem = pmm__fetch_total_mem();
    u64 free_mem = bcache__fetch_free_mem();
    u64 cap = (total_mem / PAGE_SIZE) / 4ULL;
    if (cap > BCACHE_MAX_BLOCKS)
        cap = BCACHE_MAX_BLOCKS;
    if (cap < BCACHE_MIN_BLOCKS)
        cap = BCACHE_MIN_BLOCKS;
    u64 low_thresh = total_mem / 8ULL;
    if (low_thresh < 16ULL * 1024ULL * 1024ULL)
        low_thresh = 16ULL * 1024ULL * 1024ULL;
    if (free_mem < low_thresh)
    {
        int soft_cap = blk_cnt__;
        if (soft_cap < BCACHE_MIN_BLOCKS)
            soft_cap = BCACHE_MIN_BLOCKS;
        if ((u64)soft_cap < cap)
            cap = (u64)soft_cap;
    }
    return (int)cap;
}
// locked ->
static void bcache__lru_push_head__(struct bcache_block *blk)
{
    blk->lru_prev_ = 0;
    blk->lru_next_ = lru_head__;
    if (lru_head__)
        lru_head__->lru_prev_ = blk;
    else
        lru_tail__ = blk;
    lru_head__ = blk;
}
// locked ->
static void bcache__lru_rm__(struct bcache_block *blk)
{
    if (blk->lru_prev_)
        blk->lru_prev_->lru_next_ = blk->lru_next_;
    else
        lru_head__ = blk->lru_next_;
    if (blk->lru_next_)
        blk->lru_next_->lru_prev_ = blk->lru_prev_;
    else
        lru_tail__ = blk->lru_prev_;
    blk->lru_prev_ = 0;
    blk->lru_next_ = 0;
}
// locked ->
static void bcache__lru_touch__(struct bcache_block *blk)
{
    if (lru_head__ == blk)
        return;
    bcache__lru_rm__(blk);
    bcache__lru_push_head__(blk);
}
// locked ->
static struct bcache_block *bcache__grp_blk__(int drive, u64 base_lba)
{
    u32 idx = bcache__hash(drive, base_lba);
    struct bcache_block *cur = hash_tbl__[idx];
    while (cur)
    {
        if (cur->drive_ == drive && cur->base_lba_ == base_lba)
            return cur;
        cur = cur->hash_next_;
    }
    return 0;
}
// locked ->
static void bcache__hash_insert__(struct bcache_block *blk)
{
    u32 idx = bcache__hash(blk->drive_, blk->base_lba_);
    blk->hash_next_ = hash_tbl__[idx];
    hash_tbl__[idx] = blk;
}
// locked ->
static void bcache__hash_rm__(struct bcache_block *blk)
{
    u32 idx = bcache__hash(blk->drive_, blk->base_lba_);
    struct bcache_block **pp = &hash_tbl__[idx];
    while (*pp)
    {
        if (*pp == blk)
        {
            *pp = blk->hash_next_;
            blk->hash_next_ = 0;
            return;
        }
        pp = &(*pp)->hash_next_;
    }
}
// locked ->
static void bcache__dirty_add__(struct bcache_block *blk)
{
    if (!blk || blk->is_on_dirty_)
        return;
    blk->dirty_prev_ = dirty_tail__;
    blk->dirty_next_ = 0;
    if (dirty_tail__)
        dirty_tail__->dirty_next_ = blk;
    else
        dirty_head__ = blk;
    dirty_tail__ = blk;
    blk->is_on_dirty_ = true;
}
// locked ->
static void bcache__dirty_rm__(struct bcache_block *blk)
{
    if (!blk || !blk->is_on_dirty_)
        return;
    if (blk->dirty_prev_)
        blk->dirty_prev_->dirty_next_ = blk->dirty_next_;
    else
        dirty_head__ = blk->dirty_next_;
    if (blk->dirty_next_)
        blk->dirty_next_->dirty_prev_ = blk->dirty_prev_;
    else
        dirty_tail__ = blk->dirty_prev_;
    blk->dirty_prev_ = 0;
    blk->dirty_next_ = 0;
    blk->is_on_dirty_ = false;
}
// locked ->
static int bcache__flush_blk__(struct bcache_block *blk)
{
    if (!blk || blk->dirty_mask_ == 0)
    {
        if (blk && blk->is_on_dirty_)
            bcache__dirty_rm__(blk);
        return 0;
    }
    if (blk->dirty_mask_ == 0xFF)
    {
        if (blk__write_sects_contig(blk->drive_, blk->base_lba_, BLOCK_SECTORS, blk->data_) != 0)
            return -err_io;
        blk->dirty_mask_ = 0;
        bcache__dirty_rm__(blk);
        return 0;
    }
    int s = 0;
    while (s < BLOCK_SECTORS)
    {
        if (!(blk->dirty_mask_ & (1U << s)))
        {
            s++;
            continue;
        }
        int run_start = s;
        while (s < BLOCK_SECTORS && (blk->dirty_mask_ & (1U << s)))
            s++;
        u8 run_len = (u8)(s - run_start);
        if (blk__write_sects(blk->drive_, blk->base_lba_ + (u64)run_start, run_len, blk->data_ + (run_start * SECTOR_SIZE)) != 0)
            return -err_io;
        for (int k = run_start; k < s; k++)
            blk->dirty_mask_ &= (u8) ~(1U << k);
    }
    if (blk->dirty_mask_ == 0)
        bcache__dirty_rm__(blk);
    return 0;
}
// locked: may drop bcache_lock__ around alloc and reacquire ->
static struct bcache_block *bcache__fetch_blk__(int drive, u64 base_lba, bool *out_alloc_fail)
{
    struct bcache_block *blk = bcache__grp_blk__(drive, base_lba);
    if (blk)
    {
        bcache__lru_touch__(blk);
        return blk;
    }
    int cap = bcache__fetch_cap();
    if (blk_cnt__ < cap && !(*out_alloc_fail))
    {
        kmutex__unlock(&bcache_lock__);
        struct bcache_block *new_blk = (struct bcache_block *)malloc_kern(sizeof(struct bcache_block));
        u8 *new_data = new_blk ? (u8 *)pmm__malloc_page_raw_flags(PMM_NO_RECLAIM) : 0;
        kmutex__lock(&bcache_lock__);
        if (new_blk && new_data)
        {
            struct bcache_block *race = bcache__grp_blk__(drive, base_lba);
            if (race)
            {
                kmutex__unlock(&bcache_lock__);
                pmm__mfree_page(new_data);
                mfree_kern(new_blk);
                kmutex__lock(&bcache_lock__);
                race = bcache__grp_blk__(drive, base_lba);
                if (race)
                {
                    bcache__lru_touch__(race);
                    return race;
                }
                return 0;
            }
            memset(new_blk, 0, sizeof(struct bcache_block));
            new_blk->drive_ = drive;
            new_blk->base_lba_ = base_lba;
            new_blk->data_ = new_data;
            bcache__hash_insert__(new_blk);
            bcache__lru_push_head__(new_blk);
            blk_cnt__++;
            return new_blk;
        }
        if (new_blk)
            mfree_kern(new_blk);
        if (new_data)
            pmm__mfree_page(new_data);
        *out_alloc_fail = true;
    }
    struct bcache_block *victim = lru_tail__;
    while (victim)
    {
        if (victim->dirty_mask_ == 0 || bcache__flush_blk__(victim) == 0)
            break;
        victim = victim->lru_prev_;
    }
    if (!victim)
        return 0;
    bcache__dirty_rm__(victim);
    bcache__hash_rm__(victim);
    victim->drive_ = drive;
    victim->base_lba_ = base_lba;
    victim->valid_mask_ = 0;
    victim->dirty_mask_ = 0;
    bcache__hash_insert__(victim);
    bcache__lru_touch__(victim);
    return victim;
}
// locked ->
static int bcache__populate_sects__(struct bcache_block *blk, u8 needed_mask)
{
    if ((blk->valid_mask_ & needed_mask) == needed_mask)
        return 0;
    if (blk->valid_mask_ == 0 && blk->dirty_mask_ == 0)
    {
        if (blk__read_sects(blk->drive_, blk->base_lba_, BLOCK_SECTORS, blk->data_, true) == 0)
        {
            blk->valid_mask_ = 0xFF;
            return 0;
        }
    }
    u8 missing = needed_mask & (u8)(~blk->valid_mask_);
    int s = 0;
    while (s < BLOCK_SECTORS)
    {
        if (!(missing & (1U << s)))
        {
            s++;
            continue;
        }
        int run_start = s;
        while (s < BLOCK_SECTORS && (missing & (1U << s)))
            s++;
        u8 run_len = (u8)(s - run_start);
        if (blk__read_sects(blk->drive_, blk->base_lba_ + (u32)run_start, run_len, blk->data_ + (run_start * SECTOR_SIZE), false) != 0)
            return -err_io;
        for (int k = run_start; k < s; k++)
            blk->valid_mask_ |= (u8)(1U << k);
    }
    return 0;
}
void bcache__init(void)
{
    u8 *dma_buf = bcache_dma_buf__;
    if (!dma_buf)
        dma_buf = (u8 *)pmm__malloc_pages_raw_flags(16, PMM_NO_RECLAIM);
    u8 *flush_buf = bcache_flush_buf__;
    if (!flush_buf)
        flush_buf = (u8 *)pmm__malloc_pages_raw_flags(BCACHE_FLUSH_RUN_BLOCKS, PMM_NO_RECLAIM);
    kmutex__lock(&bcache_lock__);
    memset(hash_tbl__, 0, sizeof(hash_tbl__));
    lru_head__ = 0;
    lru_tail__ = 0;
    dirty_head__ = 0;
    dirty_tail__ = 0;
    blk_cnt__ = 0;
    last_drive__ = -1;
    last_next_lba__ = ~0ULL;
    seq_hits__ = 0;
    bcache_dma_buf__ = dma_buf;
    bcache_dma_busy__ = false;
    bcache_flush_buf__ = flush_buf;
    is_bcache_init__ = true;
    kmutex__unlock(&bcache_lock__);
}
int bcache__block_count(void)
{
    if (!is_bcache_init__)
        return 0;
    int cnt = __atomic_load_n(&blk_cnt__, __ATOMIC_RELAXED);
    return (cnt > 0) ? cnt : 0;
}
int bcache__shrink_ex(int max_blocks, bool allow_dirty_io)
{
    if (!is_bcache_init__ || max_blocks <= 0)
        return 0;
    if (!kmutex__trylock(&bcache_lock__))
        return 0;
    int freed = 0;
    struct bcache_block *reap_head = 0;
    struct bcache_block *cur = lru_tail__;
    while (freed < max_blocks && cur)
    {
        struct bcache_block *victim = cur;
        cur = cur->lru_prev_;
        if (victim->dirty_mask_ != 0)
            continue;
        bcache__dirty_rm__(victim);
        bcache__hash_rm__(victim);
        bcache__lru_rm__(victim);
        blk_cnt__--;
        victim->lru_next_ = reap_head;
        reap_head = victim;
        freed++;
    }
    if (allow_dirty_io && freed < max_blocks)
    {
        cur = lru_tail__;
        while (freed < max_blocks && cur)
        {
            struct bcache_block *victim = cur;
            cur = cur->lru_prev_;
            if (victim->dirty_mask_ != 0 && bcache__flush_blk__(victim) != 0)
                continue;
            bcache__dirty_rm__(victim);
            bcache__hash_rm__(victim);
            bcache__lru_rm__(victim);
            blk_cnt__--;
            victim->lru_next_ = reap_head;
            reap_head = victim;
            freed++;
        }
    }
    kmutex__unlock(&bcache_lock__);
    while (reap_head)
    {
        struct bcache_block *victim = reap_head;
        reap_head = victim->lru_next_;
        if (victim->data_)
            pmm__mfree_page(victim->data_);
        mfree_kern(victim);
    }
    return freed;
}
int bcache__shrink(int max_blocks)
{
    return bcache__shrink_ex(max_blocks, true);
}
// locked ->
static int bcache__fill_run__(int drive, u64 start_base, int max_blocks, bool *out_alloc_fail)
{
    if (*out_alloc_fail || max_blocks < 2 || !bcache_dma_buf__ || bcache_dma_busy__)
        return 0;
    if (max_blocks > 16)
        max_blocks = 16;
    int run = 0;
    while (run < max_blocks)
    {
        u64 target_base = start_base + (u64)(run * BLOCK_SECTORS);
        if (bcache__grp_blk__(drive, target_base))
            break;
        run++;
    }
    if (run < 2)
        return 0;
    bcache_dma_busy__ = true;
    u64 start_gen = bcache_write_gen__;
    int res = blk__read_sects(drive, start_base, (u8)(run * BLOCK_SECTORS), bcache_dma_buf__, true);
    if (res != 0)
    {
        bcache_dma_busy__ = false;
        return -err_io;
    }
    int filled = 0;
    for (int i = 0; i < run; i++)
    {
        u64 target_base = start_base + (u64)(i * BLOCK_SECTORS);
        struct bcache_block *blk = bcache__fetch_blk__(drive, target_base, out_alloc_fail);
        if (!blk || *out_alloc_fail)
            break;
        if (bcache_write_gen__ != start_gen)
            break;
        if (blk->valid_mask_ == 0 && blk->dirty_mask_ == 0)
        {
            memcpy(blk->data_, bcache_dma_buf__ + (usize)i * PAGE_SIZE, PAGE_SIZE);
            blk->valid_mask_ = 0xFF;
            filled++;
        }
    }
    bcache_dma_busy__ = false;
    return filled;
}
// locked ->
static void bcache__readahead__(int drive, u64 start_lba, bool *out_alloc_fail)
{
    if (*out_alloc_fail)
        return;
    if (bcache__fetch_free_mem() < 16ULL * 1024ULL * 1024ULL)
        return;
    if (blk_cnt__ + BCACHE_READAHEAD_BLOCKS > bcache__fetch_cap())
        return;
    const struct blk_dev *bd = blk__fetch_dev(drive);
    u64 dev_sects = bd ? bd->total_sects_ : 0;
    u64 base = start_lba & ~7ULL;
    int i = 0;
    while (i < BCACHE_READAHEAD_BLOCKS && !(*out_alloc_fail))
    {
        u64 target_base = base + (u64)(i * BLOCK_SECTORS);
        if (target_base < base || (dev_sects > 0 && target_base + BLOCK_SECTORS > dev_sects))
            break;
        if (bcache__grp_blk__(drive, target_base))
        {
            i++;
            continue;
        }
        int run_cap = BCACHE_READAHEAD_BLOCKS - i;
        if (dev_sects > 0)
        {
            u64 avail_blks = (dev_sects - target_base) / BLOCK_SECTORS;
            if ((u64)run_cap > avail_blks)
                run_cap = (int)avail_blks;
            if (run_cap <= 0)
                break;
        }
        int filled = bcache__fill_run__(drive, target_base, run_cap, out_alloc_fail);
        if (filled < 0)
            break;
        if (filled > 0)
        {
            i += filled;
            continue;
        }
        struct bcache_block *blk = bcache__fetch_blk__(drive, target_base, out_alloc_fail);
        if (!blk || *out_alloc_fail)
            break;
        if (blk->valid_mask_ == 0 && blk->dirty_mask_ == 0)
        {
            if (blk__read_sects(drive, target_base, BLOCK_SECTORS, blk->data_, true) == 0)
                blk->valid_mask_ = 0xFF;
        }
        i++;
    }
}
static int bcache__prep_drive(int drive, u64 lba, u64 cnt, int *out_drive, u64 *out_lba, bool *out_bypass)
{
    const struct blk_dev *bd = blk__fetch_dev(drive);
    if (!bd)
    {
        *out_drive = drive;
        *out_lba = lba;
        *out_bypass = false;
        return 0;
    }
    if (cnt > 0 && (lba + cnt < lba || lba + cnt > bd->total_sects_))
        return -err_inval;
    if (bd->is_part_ && bd->parent_drive_ >= 0)
    {
        *out_drive = bd->parent_drive_;
        *out_lba = bd->part_start_lba_ + lba;
        const struct blk_dev *pbd = blk__fetch_dev(bd->parent_drive_);
        *out_bypass = (bd->is_bcache_bypass_ || (pbd && pbd->is_bcache_bypass_));
        return 0;
    }
    *out_drive = drive;
    *out_lba = lba;
    *out_bypass = bd->is_bcache_bypass_;
    return 0;
}
int bcache__read_sects(int drive, u64 lba, u8 cnt, u8 *buf)
{
    if (cnt == 0)
        return 0;
    int phys_drv = drive;
    u64 phys_lba = lba;
    bool is_bypass = false;
    if (bcache__prep_drive(drive, lba, (u64)cnt, &phys_drv, &phys_lba, &is_bypass) != 0)
        return -err_inval;
    drive = phys_drv;
    lba = phys_lba;
    if (!is_bcache_init__ || is_bypass)
        return blk__read_sects(drive, lba, cnt, buf, false);
    kmutex__lock(&bcache_lock__);
    if (drive == last_drive__ && lba == last_next_lba__)
    {
        seq_hits__++;
    }
    else
    {
        last_drive__ = drive;
        seq_hits__ = 0;
    }
    bool alloc_fail = false;
    u32 done = 0;
    while (done < cnt)
    {
        u64 cur_lba = lba + done;
        u64 base = cur_lba & ~7ULL;
        u32 sec_off = (u32)(cur_lba & 7ULL);
        u32 rem_sects = (u32)(cnt - done);
        u32 chunk = BLOCK_SECTORS - sec_off;
        if (chunk > rem_sects)
            chunk = rem_sects;
        struct bcache_block *blk = bcache__grp_blk__(drive, base);
        if (!blk)
        {
            int demand_blks = (int)((sec_off + rem_sects + 7U) / 8U);
            if (demand_blks < 2 && seq_hits__ >= 1 && blk_cnt__ + BCACHE_READAHEAD_BLOCKS <= bcache__fetch_cap() && bcache__fetch_free_mem() >= 16ULL * 1024ULL * 1024ULL)
                demand_blks = BCACHE_READAHEAD_BLOCKS;
            if (demand_blks >= 2)
                bcache__fill_run__(drive, base, demand_blks, &alloc_fail);
            blk = bcache__fetch_blk__(drive, base, &alloc_fail);
        }
        else
        {
            bcache__lru_touch__(blk);
        }
        u8 needed_mask = 0;
        for (u32 k = 0; k < chunk; k++)
            needed_mask |= (u8)(1U << (sec_off + k));
        if (!blk)
        {
            kmutex__unlock(&bcache_lock__);
            int res = blk__read_sects(drive, cur_lba, (u8)chunk, buf + (done * SECTOR_SIZE), false);
            if (res != 0)
                return -err_io;
            done += chunk;
            kmutex__lock(&bcache_lock__);
            continue;
        }
        if (bcache__populate_sects__(blk, needed_mask) != 0)
        {
            kmutex__unlock(&bcache_lock__);
            return -err_io;
        }
        memcpy(buf + (done * SECTOR_SIZE), blk->data_ + (sec_off * SECTOR_SIZE), chunk * SECTOR_SIZE);
        done += chunk;
    }
    last_next_lba__ = lba + cnt;
    if (seq_hits__ >= 1)
        bcache__readahead__(drive, last_next_lba__, &alloc_fail);
    kmutex__unlock(&bcache_lock__);
    return 0;
}
int bcache__read_bytes(int drive, u64 lba, u32 byte_off, u32 len, u8 *buf)
{
    if (len == 0)
        return 0;
    u64 sec_add = (u64)(byte_off / SECTOR_SIZE);
    if (lba > 0xFFFFFFFFFFFFFFFFULL - sec_add)
        return -err_inval;
    u64 cur_lba = lba + sec_add;
    u32 sec_byte = byte_off % SECTOR_SIZE;
    u64 span_sects = ((u64)sec_byte + (u64)len + (SECTOR_SIZE - 1U)) / SECTOR_SIZE;
    int phys_drv = drive;
    u64 phys_lba = cur_lba;
    bool is_bypass = false;
    if (bcache__prep_drive(drive, cur_lba, span_sects, &phys_drv, &phys_lba, &is_bypass) != 0)
        return -err_inval;
    drive = phys_drv;
    cur_lba = phys_lba;
    if (!is_bcache_init__ || is_bypass)
    {
        u8 sec_buf[SECTOR_SIZE];
        u32 done = 0;
        while (done < len)
        {
            if (blk__read_sects(drive, cur_lba, 1, sec_buf, false) != 0)
                return -err_io;
            u32 take = SECTOR_SIZE - sec_byte;
            if (take > len - done)
                take = len - done;
            memcpy(buf + done, sec_buf + sec_byte, take);
            done += take;
            cur_lba++;
            sec_byte = 0;
        }
        return 0;
    }
    kmutex__lock(&bcache_lock__);
    bcache_write_gen__++;
    bool alloc_fail = false;
    u32 done = 0;
    while (done < len)
    {
        u64 base = cur_lba & ~7ULL;
        u32 sec_off = (u32)(cur_lba & 7ULL);
        u32 blk_byte_off = sec_off * SECTOR_SIZE + sec_byte;
        u32 take = PAGE_SIZE - blk_byte_off;
        if (take > len - done)
            take = len - done;
        u32 first_sec = blk_byte_off / SECTOR_SIZE;
        u32 last_sec = (blk_byte_off + take - 1U) / SECTOR_SIZE;
        u8 needed_mask = 0;
        for (u32 k = first_sec; k <= last_sec; k++)
            needed_mask |= (u8)(1U << k);
        struct bcache_block *blk = bcache__fetch_blk__(drive, base, &alloc_fail);
        if (!blk)
        {
            kmutex__unlock(&bcache_lock__);
            u8 sec_buf[SECTOR_SIZE];
            u32 sub_done = 0;
            u64 fb_lba = cur_lba;
            u32 fb_off = sec_byte;
            while (sub_done < take)
            {
                if (blk__read_sects(drive, fb_lba, 1, sec_buf, false) != 0)
                    return -err_io;
                u32 chunk = SECTOR_SIZE - fb_off;
                if (chunk > take - sub_done)
                    chunk = take - sub_done;
                memcpy(buf + done + sub_done, sec_buf + fb_off, chunk);
                sub_done += chunk;
                fb_lba++;
                fb_off = 0;
            }
            done += take;
            u32 next_off = blk_byte_off + take;
            cur_lba = base + (next_off / SECTOR_SIZE);
            sec_byte = next_off % SECTOR_SIZE;
            kmutex__lock(&bcache_lock__);
            continue;
        }
        if (bcache__populate_sects__(blk, needed_mask) != 0)
        {
            kmutex__unlock(&bcache_lock__);
            return -err_io;
        }
        memcpy(buf + done, blk->data_ + blk_byte_off, take);
        done += take;
        u32 next_off = blk_byte_off + take;
        cur_lba = base + (next_off / SECTOR_SIZE);
        sec_byte = next_off % SECTOR_SIZE;
    }
    kmutex__unlock(&bcache_lock__);
    return 0;
}
int bcache__write_sects(int drive, u64 lba, u8 cnt, const u8 *buf)
{
    if (cnt == 0)
        return 0;
    int phys_drv = drive;
    u64 phys_lba = lba;
    bool is_bypass = false;
    if (bcache__prep_drive(drive, lba, (u64)cnt, &phys_drv, &phys_lba, &is_bypass) != 0)
        return -err_inval;
    drive = phys_drv;
    lba = phys_lba;
    if (!is_bcache_init__ || is_bypass)
        return blk__write_sects(drive, lba, cnt, buf);
    kmutex__lock(&bcache_lock__);
    bcache_write_gen__++;
    bool alloc_fail = false;
    u32 done = 0;
    while (done < cnt)
    {
        u64 cur_lba = lba + done;
        u64 base = cur_lba & ~7ULL;
        u32 sec_off = (u32)(cur_lba & 7ULL);
        u32 chunk = BLOCK_SECTORS - sec_off;
        if (chunk > (u32)(cnt - done))
            chunk = (u32)(cnt - done);
        struct bcache_block *blk = bcache__fetch_blk__(drive, base, &alloc_fail);
        if (!blk)
        {
            kmutex__unlock(&bcache_lock__);
            int res = blk__write_sects(drive, cur_lba, (u8)chunk, buf + (done * SECTOR_SIZE));
            if (res != 0)
                return -err_io;
            done += chunk;
            kmutex__lock(&bcache_lock__);
            continue;
        }
        memcpy(blk->data_ + (sec_off * SECTOR_SIZE), buf + (done * SECTOR_SIZE), chunk * SECTOR_SIZE);
        for (u32 k = 0; k < chunk; k++)
        {
            u8 bit = (u8)(1U << (sec_off + k));
            blk->valid_mask_ |= bit;
            blk->dirty_mask_ |= bit;
        }
        bcache__dirty_add__(blk);
        done += chunk;
    }
    kmutex__unlock(&bcache_lock__);
    return 0;
}
int bcache__write_bytes(int drive, u64 lba, u32 byte_off, u32 len, const u8 *buf)
{
    if (len == 0)
        return 0;
    u64 sec_add = (u64)(byte_off / SECTOR_SIZE);
    if (lba > 0xFFFFFFFFFFFFFFFFULL - sec_add)
        return -err_inval;
    u64 cur_lba = lba + sec_add;
    u32 sec_byte = byte_off % SECTOR_SIZE;
    u64 span_sects = ((u64)sec_byte + (u64)len + (SECTOR_SIZE - 1U)) / SECTOR_SIZE;
    int phys_drv = drive;
    u64 phys_lba = cur_lba;
    bool is_bypass = false;
    if (bcache__prep_drive(drive, cur_lba, span_sects, &phys_drv, &phys_lba, &is_bypass) != 0)
        return -err_inval;
    drive = phys_drv;
    cur_lba = phys_lba;
    if (!is_bcache_init__ || is_bypass)
    {
        u8 sec_buf[SECTOR_SIZE];
        u32 done = 0;
        while (done < len)
        {
            u32 take = SECTOR_SIZE - sec_byte;
            if (take > len - done)
                take = len - done;
            if (take < SECTOR_SIZE)
            {
                if (blk__read_sects(drive, cur_lba, 1, sec_buf, false) != 0)
                    return -err_io;
            }
            memcpy(sec_buf + sec_byte, buf + done, take);
            if (blk__write_sects(drive, cur_lba, 1, sec_buf) != 0)
                return -err_io;
            done += take;
            cur_lba++;
            sec_byte = 0;
        }
        return 0;
    }
    kmutex__lock(&bcache_lock__);
    bcache_write_gen__++;
    bool is_alloc_fail = false;
    u32 done = 0;
    while (done < len)
    {
        u64 base = cur_lba & ~7ULL;
        u32 sec_off = (u32)(cur_lba & 7ULL);
        u32 blk_byte_off = sec_off * SECTOR_SIZE + sec_byte;
        u32 take = PAGE_SIZE - blk_byte_off;
        if (take > len - done)
            take = len - done;
        u32 first_sec = blk_byte_off / SECTOR_SIZE;
        u32 last_sec = (blk_byte_off + take - 1U) / SECTOR_SIZE;
        u8 touched_mask = 0;
        u8 need_pop_mask = 0;
        for (u32 k = first_sec; k <= last_sec; k++)
        {
            u8 bit = (u8)(1U << k);
            touched_mask |= bit;
            u32 s_start = k * SECTOR_SIZE;
            u32 s_end = s_start + SECTOR_SIZE;
            if (blk_byte_off > s_start || (blk_byte_off + take) < s_end)
                need_pop_mask |= bit;
        }
        struct bcache_block *blk = bcache__fetch_blk__(drive, base, &is_alloc_fail);
        if (!blk)
        {
            kmutex__unlock(&bcache_lock__);
            u8 sec_buf[SECTOR_SIZE];
            u32 sub_done = 0;
            u64 fb_lba = cur_lba;
            u32 fb_off = sec_byte;
            while (sub_done < take)
            {
                u32 chunk = SECTOR_SIZE - fb_off;
                if (chunk > take - sub_done)
                    chunk = take - sub_done;
                if (chunk < SECTOR_SIZE)
                {
                    if (blk__read_sects(drive, fb_lba, 1, sec_buf, false) != 0)
                        return -err_io;
                }
                memcpy(sec_buf + fb_off, buf + done + sub_done, chunk);
                if (blk__write_sects(drive, fb_lba, 1, sec_buf) != 0)
                    return -err_io;
                sub_done += chunk;
                fb_lba++;
                fb_off = 0;
            }
            done += take;
            u32 next_off = blk_byte_off + take;
            cur_lba = base + (next_off / SECTOR_SIZE);
            sec_byte = next_off % SECTOR_SIZE;
            kmutex__lock(&bcache_lock__);
            continue;
        }
        if (need_pop_mask != 0 && bcache__populate_sects__(blk, need_pop_mask) != 0)
        {
            kmutex__unlock(&bcache_lock__);
            return -err_io;
        }
        memcpy(blk->data_ + blk_byte_off, buf + done, take);
        blk->valid_mask_ |= touched_mask;
        blk->dirty_mask_ |= touched_mask;
        bcache__dirty_add__(blk);
        done += take;
        u32 next_off = blk_byte_off + take;
        cur_lba = base + (next_off / SECTOR_SIZE);
        sec_byte = next_off % SECTOR_SIZE;
    }
    kmutex__unlock(&bcache_lock__);
    return 0;
}
// locked ->
static bool is_blk_before(const struct bcache_block *a, const struct bcache_block *b)
{
    if (a->drive_ != b->drive_)
        return a->drive_ < b->drive_;
    return a->base_lba_ < b->base_lba_;
}
// locked ->
static void bcache__sort_batch__(int cnt)
{
    for (int gap = cnt / 2; gap > 0; gap /= 2)
    {
        for (int i = gap; i < cnt; i++)
        {
            struct bcache_block *tmp = bcache_flush_batch__[i];
            int j = i;
            while (j >= gap && is_blk_before(tmp, bcache_flush_batch__[j - gap]))
            {
                bcache_flush_batch__[j] = bcache_flush_batch__[j - gap];
                j -= gap;
            }
            bcache_flush_batch__[j] = tmp;
        }
    }
}
// locked ->
static void bcache__flush_dirty_locked__(int filter_drive, u64 rstart, u64 rend, u64 *out_drive_mask)
{
    for (;;)
    {
        int cnt = 0;
        struct bcache_block *cur = dirty_head__;
        while (cur && cnt < BCACHE_FLUSH_BATCH)
        {
            struct bcache_block *nxt = cur->dirty_next_;
            if (cur->dirty_mask_ == 0)
            {
                bcache__dirty_rm__(cur);
                cur = nxt;
                continue;
            }
            bool is_match = (filter_drive < 0) || (cur->drive_ == filter_drive && cur->base_lba_ + BLOCK_SECTORS > rstart && cur->base_lba_ < rend);
            if (is_match)
                bcache_flush_batch__[cnt++] = cur;
            cur = nxt;
        }
        if (cnt == 0)
            break;
        bcache__sort_batch__(cnt);
        int flushed_cnt = 0;
        int i = 0;
        while (i < cnt)
        {
            struct bcache_block *b0 = bcache_flush_batch__[i];
            int drv = b0->drive_;
            if (b0->dirty_mask_ == 0xFF && bcache_flush_buf__)
            {
                int run = 1;
                while (i + run < cnt && run < BCACHE_FLUSH_RUN_BLOCKS)
                {
                    struct bcache_block *bn = bcache_flush_batch__[i + run];
                    if (bn->drive_ != drv || bn->dirty_mask_ != 0xFF)
                        break;
                    if (bn->base_lba_ != b0->base_lba_ + (u64)run * BLOCK_SECTORS)
                        break;
                    run++;
                }
                if (run >= 2)
                {
                    for (int k = 0; k < run; k++)
                        memcpy(bcache_flush_buf__ + (usize)k * PAGE_SIZE, bcache_flush_batch__[i + k]->data_, PAGE_SIZE);
                    if (blk__write_sects_contig(drv, b0->base_lba_, (u32)(run * BLOCK_SECTORS), bcache_flush_buf__) == 0)
                    {
                        for (int k = 0; k < run; k++)
                        {
                            bcache_flush_batch__[i + k]->dirty_mask_ = 0;
                            bcache__dirty_rm__(bcache_flush_batch__[i + k]);
                        }
                        if (drv >= 0 && drv < BLKDEV_MAX)
                            *out_drive_mask |= (1ULL << drv);
                        flushed_cnt += run;
                        i += run;
                        continue;
                    }
                    for (int k = 0; k < run; k++)
                    {
                        if (bcache__flush_blk__(bcache_flush_batch__[i + k]) == 0)
                        {
                            if (drv >= 0 && drv < BLKDEV_MAX)
                                *out_drive_mask |= (1ULL << drv);
                            flushed_cnt++;
                        }
                    }
                    i += run;
                    continue;
                }
            }
            if (bcache__flush_blk__(b0) == 0)
            {
                if (drv >= 0 && drv < BLKDEV_MAX)
                    *out_drive_mask |= (1ULL << drv);
                flushed_cnt++;
            }
            i++;
        }
        if (flushed_cnt == 0)
            break;
    }
}
void bcache__flush(void)
{
    if (!is_bcache_init__)
        return;
    kmutex__lock(&bcache_lock__);
    u64 drive_mask = 0;
    bcache__flush_dirty_locked__(-1, 0ULL, ~0ULL, &drive_mask);
    for (int d = 0; d < BLKDEV_MAX; d++)
    {
        if (drive_mask & (1ULL << d))
            blk__flush(d);
    }
    kmutex__unlock(&bcache_lock__);
}
static void bcache__drive_range(int drive, int *out_phys, u64 *out_start, u64 *out_end)
{
    const struct blk_dev *bd = blk__fetch_dev(drive);
    if (bd && bd->is_part_ && bd->parent_drive_ >= 0)
    {
        *out_phys = bd->parent_drive_;
        *out_start = bd->part_start_lba_;
        *out_end = bd->part_start_lba_ + bd->total_sects_;
        return;
    }
    *out_phys = drive;
    *out_start = 0ULL;
    *out_end = ~0ULL;
}
void bcache__flush_drive(int drive)
{
    if (!is_bcache_init__)
    {
        blk__flush(drive);
        return;
    }
    int phys_drv = drive;
    u64 rstart = 0;
    u64 rend = ~0ULL;
    bcache__drive_range(drive, &phys_drv, &rstart, &rend);
    kmutex__lock(&bcache_lock__);
    u64 drive_mask = 0;
    bcache__flush_dirty_locked__(phys_drv, rstart, rend, &drive_mask);
    if (phys_drv >= 0 && phys_drv < BLKDEV_MAX && (drive_mask & (1ULL << phys_drv)))
        blk__flush(phys_drv);
    kmutex__unlock(&bcache_lock__);
}
void bcache__invalidate_drive(int drive)
{
    if (!is_bcache_init__)
        return;
    int phys_drv = drive;
    u64 rstart = 0;
    u64 rend = ~0ULL;
    bcache__drive_range(drive, &phys_drv, &rstart, &rend);
    struct bcache_block *reap_head = 0;
    kmutex__lock(&bcache_lock__);
    bcache_write_gen__++;
    if (last_drive__ == phys_drv)
    {
        last_drive__ = -1;
        seq_hits__ = 0;
    }
    struct bcache_block *cur = lru_head__;
    while (cur)
    {
        struct bcache_block *nxt = cur->lru_next_;
        if (cur->drive_ == phys_drv &&
            cur->base_lba_ + BLOCK_SECTORS > rstart && cur->base_lba_ < rend)
        {
            if (cur->dirty_mask_ != 0)
                bcache__flush_blk__(cur);
            bcache__dirty_rm__(cur);
            bcache__hash_rm__(cur);
            bcache__lru_rm__(cur);
            blk_cnt__--;
            cur->lru_next_ = reap_head;
            reap_head = cur;
        }
        cur = nxt;
    }
    kmutex__unlock(&bcache_lock__);
    while (reap_head)
    {
        struct bcache_block *victim = reap_head;
        reap_head = victim->lru_next_;
        if (victim->data_)
            pmm__mfree_page(victim->data_);
        mfree_kern(victim);
    }
}

// end