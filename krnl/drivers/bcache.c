// bcache.c
// last updated: 17/11/2026
#include "bcache.h"
#include "ata.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "mm/pmm.h"
#include "core/lock.h"
#include "posix/errno.h"
// ideally we'd raise bcache's definitions for the sake and speed
// of GCC and ESPECIALLY G++; while helps they still stagger on a
// cold start with the OS
#define SECTOR_SIZE 512
#define BLOCK_SECTORS 8
#define BCACHE_HASH_BUCKETS 4096
#define BCACHE_MIN_BLOCKS 256
#define BCACHE_MAX_BLOCKS 16384
#define BCACHE_READAHEAD_BLOCKS 2
struct bcache_block
{
    int drive_;
    u32 base_lba_;
    u8 valid_mask_;
    u8 dirty_mask_;
    u8 *data_;
    struct bcache_block *hash_next_;
    struct bcache_block *lru_prev_;
    struct bcache_block *lru_next_;
};
static smp_spinlock_t bcache_lock__ = SMP_SPINLOCK_INIT;
static struct bcache_block *hash_tbl__[BCACHE_HASH_BUCKETS];
static struct bcache_block *lru_head__ = 0;
static struct bcache_block *lru_tail__ = 0;
static int blk_cnt__ = 0;
static bool is_bcache_init__ = false;
static int last_drive__ = -1;
static u32 last_next_lba__ = 0xFFFFFFFFU;
static u32 seq_hits__ = 0;
static inline u32 bcache__hash(int drive, u32 base_lba)
{
    u32 h = (base_lba >> 3) ^ ((u32)drive * 0x9E3779B9U);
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
static struct bcache_block *bcache__grp_blk__(int drive, u32 base_lba)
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
static int bcache__flush_blk__(struct bcache_block *blk)
{
    if (!blk || blk->dirty_mask_ == 0)
        return 0;
    if (blk->dirty_mask_ == 0xFF)
    {
        if (ata__write_sects(blk->drive_, blk->base_lba_, BLOCK_SECTORS, blk->data_) != 0)
            return -err_io;
        blk->dirty_mask_ = 0;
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
        if (ata__write_sects(blk->drive_, blk->base_lba_ + (u32)run_start, run_len, blk->data_ + (run_start * SECTOR_SIZE)) != 0)
            return -err_io;
        for (int k = run_start; k < s; k++)
            blk->dirty_mask_ &= (u8) ~(1U << k);
    }
    return 0;
}
// locked: may drop bcache_lock__ around PMM/heap alloc and reacquire ->
static struct bcache_block *bcache__fetch_blk__(int drive, u32 base_lba, irq_flags_t *flags, bool *out_alloc_fail)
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
        spin_unlock_irqrestore(&bcache_lock__, *flags);
        struct bcache_block *new_blk = (struct bcache_block *)malloc_kern(sizeof(struct bcache_block));
        u8 *new_data = new_blk ? (u8 *)pmm__malloc_page() : 0;
        spin_lock_irqsave(&bcache_lock__, flags);
        if (new_blk && new_data)
        {
            struct bcache_block *race = bcache__grp_blk__(drive, base_lba);
            if (race)
            {
                spin_unlock_irqrestore(&bcache_lock__, *flags);
                pmm__mfree_page(new_data);
                mfree_kern(new_blk);
                spin_lock_irqsave(&bcache_lock__, flags);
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
    if (!victim)
        return 0;
    if (victim->dirty_mask_ != 0)
        bcache__flush_blk__(victim);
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
        if (ata__read_sects(blk->drive_, blk->base_lba_, BLOCK_SECTORS, blk->data_) == 0)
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
        if (ata__read_sects(blk->drive_, blk->base_lba_ + (u32)run_start, run_len, blk->data_ + (run_start * SECTOR_SIZE)) != 0)
            return -err_io;
        for (int k = run_start; k < s; k++)
            blk->valid_mask_ |= (u8)(1U << k);
    }
    return 0;
}
void bcache__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&bcache_lock__, &flags);
    memset(hash_tbl__, 0, sizeof(hash_tbl__));
    lru_head__ = 0;
    lru_tail__ = 0;
    blk_cnt__ = 0;
    last_drive__ = -1;
    last_next_lba__ = 0xFFFFFFFFU;
    seq_hits__ = 0;
    is_bcache_init__ = true;
    spin_unlock_irqrestore(&bcache_lock__, flags);
}
int bcache__shrink(int max_blocks)
{
    if (!is_bcache_init__ || max_blocks <= 0)
        return 0;
    int freed = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&bcache_lock__, &flags);
    while (freed < max_blocks && lru_tail__)
    {
        struct bcache_block *victim = lru_tail__;
        if (victim->dirty_mask_ != 0)
            bcache__flush_blk__(victim);
        bcache__hash_rm__(victim);
        bcache__lru_rm__(victim);
        blk_cnt__--;
        u8 *page_ptr = victim->data_;
        spin_unlock_irqrestore(&bcache_lock__, flags);
        if (page_ptr)
            pmm__mfree_page(page_ptr);
        mfree_kern(victim);
        freed++;
        spin_lock_irqsave(&bcache_lock__, &flags);
    }
    spin_unlock_irqrestore(&bcache_lock__, flags);
    return freed;
}
// locked ->
static void bcache__readahead__(int drive, u32 start_lba, irq_flags_t *flags, bool *out_alloc_fail)
{
    if (*out_alloc_fail)
        return;
    if (bcache__fetch_free_mem() < 16ULL * 1024ULL * 1024ULL)
        return;
    if (blk_cnt__ + BCACHE_READAHEAD_BLOCKS > bcache__fetch_cap())
        return;
    u32 base = start_lba & ~7U;
    for (int i = 0; i < BCACHE_READAHEAD_BLOCKS; i++)
    {
        u32 target_base = base + (u32)(i * BLOCK_SECTORS);
        if (bcache__grp_blk__(drive, target_base))
            continue;
        struct bcache_block *blk = bcache__fetch_blk__(drive, target_base, flags, out_alloc_fail);
        if (!blk || *out_alloc_fail)
            break;
        if (blk->valid_mask_ == 0 && blk->dirty_mask_ == 0)
        {
            if (ata__read_sects(drive, target_base, BLOCK_SECTORS, blk->data_) == 0)
                blk->valid_mask_ = 0xFF;
        }
    }
}
int bcache__read_sects(int drive, u32 lba, u8 cnt, u8 *buf)
{
    if (cnt == 0)
        return 0;
    if (!is_bcache_init__)
        return ata__read_sects(drive, lba, cnt, buf);
    irq_flags_t flags;
    spin_lock_irqsave(&bcache_lock__, &flags);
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
        u32 cur_lba = lba + done;
        u32 base = cur_lba & ~7U;
        u32 sec_off = cur_lba & 7U;
        u32 chunk = BLOCK_SECTORS - sec_off;
        if (chunk > (u32)(cnt - done))
            chunk = (u32)(cnt - done);
        u8 needed_mask = 0;
        for (u32 k = 0; k < chunk; k++)
            needed_mask |= (u8)(1U << (sec_off + k));
        struct bcache_block *blk = bcache__fetch_blk__(drive, base, &flags, &alloc_fail);
        if (!blk)
        {
            spin_unlock_irqrestore(&bcache_lock__, flags);
            int res = ata__read_sects(drive, cur_lba, (u8)chunk, buf + (done * SECTOR_SIZE));
            if (res != 0)
                return -err_io;
            done += chunk;
            spin_lock_irqsave(&bcache_lock__, &flags);
            continue;
        }
        if (bcache__populate_sects__(blk, needed_mask) != 0)
        {
            spin_unlock_irqrestore(&bcache_lock__, flags);
            return -err_io;
        }
        memcpy(buf + (done * SECTOR_SIZE), blk->data_ + (sec_off * SECTOR_SIZE), chunk * SECTOR_SIZE);
        done += chunk;
    }
    last_next_lba__ = lba + cnt;
    if (seq_hits__ >= 1)
        bcache__readahead__(drive, last_next_lba__, &flags, &alloc_fail);
    spin_unlock_irqrestore(&bcache_lock__, flags);
    return 0;
}
int bcache__write_sects(int drive, u32 lba, u8 cnt, const u8 *buf)
{
    if (cnt == 0)
        return 0;
    if (!is_bcache_init__)
        return ata__write_sects(drive, lba, cnt, buf);
    irq_flags_t flags;
    spin_lock_irqsave(&bcache_lock__, &flags);
    last_drive__ = -1;
    seq_hits__ = 0;
    bool alloc_fail = false;
    u32 done = 0;
    while (done < cnt)
    {
        u32 cur_lba = lba + done;
        u32 base = cur_lba & ~7U;
        u32 sec_off = cur_lba & 7U;
        u32 chunk = BLOCK_SECTORS - sec_off;
        if (chunk > (u32)(cnt - done))
            chunk = (u32)(cnt - done);
        struct bcache_block *blk = bcache__fetch_blk__(drive, base, &flags, &alloc_fail);
        if (!blk)
        {
            spin_unlock_irqrestore(&bcache_lock__, flags);
            int res = ata__write_sects(drive, cur_lba, (u8)chunk, buf + (done * SECTOR_SIZE));
            if (res != 0)
                return -err_io;
            done += chunk;
            spin_lock_irqsave(&bcache_lock__, &flags);
            continue;
        }
        memcpy(blk->data_ + (sec_off * SECTOR_SIZE), buf + (done * SECTOR_SIZE), chunk * SECTOR_SIZE);
        for (u32 k = 0; k < chunk; k++)
        {
            u8 bit = (u8)(1U << (sec_off + k));
            blk->valid_mask_ |= bit;
            blk->dirty_mask_ |= bit;
        }
        done += chunk;
    }
    spin_unlock_irqrestore(&bcache_lock__, flags);
    return 0;
}
void bcache__flush(void)
{
    if (!is_bcache_init__)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&bcache_lock__, &flags);
    u32 drive_mask = 0;
    struct bcache_block *cur = lru_head__;
    while (cur)
    {
        if (cur->dirty_mask_ != 0)
        {
            bcache__flush_blk__(cur);
            if (cur->drive_ >= 0 && cur->drive_ < 8)
                drive_mask |= (1U << cur->drive_);
        }
        cur = cur->lru_next_;
    }
    for (int d = 0; d < 8; d++)
    {
        if (drive_mask & (1U << d))
            ata__flush_cache(d);
    }
    spin_unlock_irqrestore(&bcache_lock__, flags);
}

// end