// page_cache.c
// last updated: 26/12/2026
#include "page_cache.h"
#include "heap.h"
#include "pmm.h"
#include "core/lock.h"
#include "dlib/string.h"
#include "fs/vfs.h"
#define PC_HASH_BUCKETS 2048U
struct pc_entry
{
    u32 dev_;
    u32 ino_;
    u64 pg_idx_;
    u64 phys_;
    struct pc_entry *hash_next_;
    struct pc_entry *lru_prev_;
    struct pc_entry *lru_next_;
};
static struct pc_entry *pc_buckets__[PC_HASH_BUCKETS];
static struct pc_entry *pc_lru_head__ = 0;
static struct pc_entry *pc_lru_tail__ = 0;
static smp_spinlock_t pc_lock__ = SMP_SPINLOCK_INIT;
static u32 pc_count__ = 0;
static u64 pc_write_gen__ = 0;
static inline u32 pc_hash(u32 dev, u32 ino, u64 pg_idx)
{
    u64 h = ((u64)dev * 0x9E3779B97F4A7C15ULL) ^ ((u64)ino * 0xBF58476D1CE4E5B9ULL) ^ (pg_idx * 0x94D049BB133111EBULL);
    h ^= (h >> 30);
    return (u32)(h & (PC_HASH_BUCKETS - 1U));
}
// locked: caller holds pc_lock__ ->
static void pc_lru_push_head__(struct pc_entry *ent)
{
    ent->lru_prev_ = 0;
    ent->lru_next_ = pc_lru_head__;
    if (pc_lru_head__)
        pc_lru_head__->lru_prev_ = ent;
    else
        pc_lru_tail__ = ent;
    pc_lru_head__ = ent;
}
// locked: caller holds pc_lock__ ->
static void pc_lru_rm__(struct pc_entry *ent)
{
    if (ent->lru_prev_)
        ent->lru_prev_->lru_next_ = ent->lru_next_;
    else
        pc_lru_head__ = ent->lru_next_;
    if (ent->lru_next_)
        ent->lru_next_->lru_prev_ = ent->lru_prev_;
    else
        pc_lru_tail__ = ent->lru_prev_;
    ent->lru_prev_ = 0;
    ent->lru_next_ = 0;
}
// locked: caller holds pc_lock__ ->
static void pc_lru_touch__(struct pc_entry *ent)
{
    if (pc_lru_head__ == ent)
        return;
    pc_lru_rm__(ent);
    pc_lru_push_head__(ent);
}
// locked: caller holds pc_lock__ ->
static void pc_hash_rm__(struct pc_entry *ent)
{
    u32 b = pc_hash(ent->dev_, ent->ino_, ent->pg_idx_);
    struct pc_entry **pp = &pc_buckets__[b];
    while (*pp)
    {
        if (*pp == ent)
        {
            *pp = ent->hash_next_;
            ent->hash_next_ = 0;
            return;
        }
        pp = &(*pp)->hash_next_;
    }
}
// locked: caller holds pc_lock__ ->
static struct pc_entry *pc_grp_locked__(u32 dev, u32 ino, u64 pg_idx)
{
    u32 b = pc_hash(dev, ino, pg_idx);
    struct pc_entry *cur = pc_buckets__[b];
    while (cur)
    {
        if (cur->dev_ == dev && cur->ino_ == ino && cur->pg_idx_ == pg_idx)
            return cur;
        cur = cur->hash_next_;
    }
    return 0;
}
u32 page_cache__count(void)
{
    return __atomic_load_n(&pc_count__, __ATOMIC_RELAXED);
}
u64 page_cache__acquire(struct vfs_node *node, u64 pg_idx, u32 valid_bytes)
{
    if (!node || !node->inode_ || !node->read_)
        return 0;
    if (pg_idx >= (1ULL << 51))
        return 0;
    u32 dev = node->dev_;
    u32 ino = node->inode_;
    for (int attempt = 0; attempt < 2; attempt++)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&pc_lock__, &flags);
        struct pc_entry *hit = pc_grp_locked__(dev, ino, pg_idx);
        if (hit)
        {
            pc_lru_touch__(hit);
            u64 phys = hit->phys_;
            pmm__inc_ref(phys);
            spin_unlock_irqrestore(&pc_lock__, flags);
            return phys;
        }
        u64 snap_gen = pc_write_gen__;
        spin_unlock_irqrestore(&pc_lock__, flags);
        void *page = pmm__malloc_page();
        if (!page)
            return 0;
        u32 to_read = (valid_bytes > PAGE_SIZE) ? PAGE_SIZE : valid_bytes;
        if (to_read > 0)
        {
            int r = node->read_(node, pg_idx * PAGE_SIZE, to_read, (u8 *)page);
            if (r < 0)
            {
                pmm__mfree_page(page);
                return 0;
            }
        }
        struct pc_entry *ent = (struct pc_entry *)malloc_kern(sizeof(struct pc_entry));
        if (!ent)
        {
            pmm__mfree_page(page);
            return 0;
        }
        ent->dev_ = dev;
        ent->ino_ = ino;
        ent->pg_idx_ = pg_idx;
        ent->phys_ = (u64)page;
        ent->hash_next_ = 0;
        ent->lru_prev_ = 0;
        ent->lru_next_ = 0;
        spin_lock_irqsave(&pc_lock__, &flags);
        struct pc_entry *race = pc_grp_locked__(dev, ino, pg_idx);
        if (race)
        {
            pc_lru_touch__(race);
            u64 phys = race->phys_;
            pmm__inc_ref(phys);
            spin_unlock_irqrestore(&pc_lock__, flags);
            pmm__mfree_page(page);
            mfree_kern(ent);
            return phys;
        }
        if (pc_write_gen__ != snap_gen && attempt == 0)
        {
            spin_unlock_irqrestore(&pc_lock__, flags);
            pmm__mfree_page(page);
            mfree_kern(ent);
            continue;
        }
        u32 b = pc_hash(dev, ino, pg_idx);
        ent->hash_next_ = pc_buckets__[b];
        pc_buckets__[b] = ent;
        pc_lru_push_head__(ent);
        pmm__inc_ref((u64)page);
        __atomic_add_fetch(&pc_count__, 1U, __ATOMIC_RELEASE);
        spin_unlock_irqrestore(&pc_lock__, flags);
        return (u64)page;
    }
    return 0;
}
void page_cache__sync_read(u32 dev, u32 ino, u64 off, u32 len, u8 *dst)
{
    if (!ino || !len || !dst || off > ~0ULL - (u64)len || page_cache__count() == 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&pc_lock__, &flags);
    u32 done = 0;
    while (done < len)
    {
        u64 cur_off = off + (u64)done;
        u64 pg_idx = cur_off >> 12;
        u32 pg_off = (u32)(cur_off & 0xFFFULL);
        u32 chunk = PAGE_SIZE - pg_off;
        if (chunk > len - done)
            chunk = len - done;
        struct pc_entry *ent = pc_grp_locked__(dev, ino, pg_idx);
        if (ent && ent->phys_)
            memcpy(dst + done, (const u8 *)ent->phys_ + pg_off, chunk);
        done += chunk;
    }
    spin_unlock_irqrestore(&pc_lock__, flags);
}
void page_cache__sync_write(u32 dev, u32 ino, u64 off, u32 len, const u8 *src)
{
    if (!ino || !len || !src || off > ~0ULL - (u64)len)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&pc_lock__, &flags);
    pc_write_gen__++;
    if (page_cache__count() == 0)
    {
        spin_unlock_irqrestore(&pc_lock__, flags);
        return;
    }
    u32 done = 0;
    while (done < len)
    {
        u64 cur_off = off + (u64)done;
        u64 pg_idx = cur_off >> 12;
        u32 pg_off = (u32)(cur_off & 0xFFFULL);
        u32 chunk = PAGE_SIZE - pg_off;
        if (chunk > len - done)
            chunk = len - done;
        struct pc_entry *ent = pc_grp_locked__(dev, ino, pg_idx);
        if (ent && ent->phys_)
            memcpy((u8 *)ent->phys_ + pg_off, src + done, chunk);
        done += chunk;
    }
    spin_unlock_irqrestore(&pc_lock__, flags);
}
void page_cache__truncate(u32 dev, u32 ino, u64 new_len)
{
    if (!ino)
        return;
    u64 boundary_pg = new_len >> 12;
    u32 boundary_off = (u32)(new_len & 0xFFFULL);
    struct pc_entry *reap_head = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pc_lock__, &flags);
    pc_write_gen__++;
    if (page_cache__count() == 0)
    {
        spin_unlock_irqrestore(&pc_lock__, flags);
        return;
    }
    for (u32 b = 0; b < PC_HASH_BUCKETS; b++)
    {
        struct pc_entry **pp = &pc_buckets__[b];
        while (*pp)
        {
            struct pc_entry *cur = *pp;
            if (cur->dev_ == dev && cur->ino_ == ino)
            {
                if (cur->pg_idx_ == boundary_pg && boundary_off > 0)
                {
                    memset((u8 *)cur->phys_ + boundary_off, 0, PAGE_SIZE - boundary_off);
                }
                else if (cur->pg_idx_ > boundary_pg || (cur->pg_idx_ == boundary_pg && boundary_off == 0))
                {
                    memset((u8 *)cur->phys_, 0, PAGE_SIZE);
                    if (pmm__fetch_ref(cur->phys_) <= 1U)
                    {
                        *pp = cur->hash_next_;
                        pc_lru_rm__(cur);
                        cur->hash_next_ = reap_head;
                        reap_head = cur;
                        __atomic_sub_fetch(&pc_count__, 1U, __ATOMIC_RELEASE);
                        continue;
                    }
                }
            }
            pp = &cur->hash_next_;
        }
    }
    spin_unlock_irqrestore(&pc_lock__, flags);
    while (reap_head)
    {
        struct pc_entry *victim = reap_head;
        reap_head = victim->hash_next_;
        pmm__mfree_page((void *)victim->phys_);
        mfree_kern(victim);
    }
}
void page_cache__reap_unused(void)
{
    page_cache__shrink(0x7FFFFFFF);
}
int page_cache__shrink(int max_pages)
{
    if (max_pages <= 0 || page_cache__count() == 0)
        return 0;
    struct pc_entry *reap_head = 0;
    int reaped = 0;
    irq_flags_t flags = irq_save();
    if (!smp__trylock(&pc_lock__))
    {
        irq_restore(flags);
        return 0;
    }
    struct pc_entry *cur = pc_lru_tail__;
    while (cur && reaped < max_pages)
    {
        struct pc_entry *prev = cur->lru_prev_;
        if (pmm__fetch_ref(cur->phys_) <= 1U)
        {
            pc_lru_rm__(cur);
            pc_hash_rm__(cur);
            cur->hash_next_ = reap_head;
            reap_head = cur;
            __atomic_sub_fetch(&pc_count__, 1U, __ATOMIC_RELEASE);
            reaped++;
        }
        cur = prev;
    }
    spin_unlock_irqrestore(&pc_lock__, flags);
    while (reap_head)
    {
        struct pc_entry *victim = reap_head;
        reap_head = victim->hash_next_;
        pmm__mfree_page((void *)victim->phys_);
        mfree_kern(victim);
    }
    return reaped;
}

// end