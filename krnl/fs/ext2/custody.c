// custody.c
// last updated: 15/12/2026
#include "fs/custody.h"
#include "posix/errno.h"
#include "arch/smp.h"
#include "core/lock.h"
#include "dlib/string.h"
#include "mm/heap.h"
#define CUSTODY_SETS 256
#define CUSTODY_WAYS 4
#define CUSTODY_TOTAL (CUSTODY_SETS * CUSTODY_WAYS)
struct custody_entry
{
    const void *fs_;
    char path_[256];
    u32 ino_;
    struct ext2_inode inode_;
    u32 last_acc_;
    bool is_valid_;
    bool is_negative_;
};
static struct custody_entry *custody_table__ = 0;
static u32 custody_acc_cnt__ = 0;
static bool is_custody_init__ = false;
static smp_spinlock_t custody_lock__ = SMP_SPINLOCK_INIT;
static inline char custody__lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}
static bool custody__case_eq(const char *a, const char *b)
{
    while (*a && *b)
    {
        if (custody__lower(*a++) != custody__lower(*b++))
            return false;
    }
    return *a == *b;
}
static bool custody__case_prefix(const char *full, const char *prefix, usize pre_len)
{
    for (usize i = 0; i < pre_len; i++)
    {
        if (!full[i] || custody__lower(full[i]) != custody__lower(prefix[i]))
            return false;
    }
    return full[pre_len] == '\0' || full[pre_len] == '/' ||
           (pre_len > 0 && prefix[pre_len - 1] == '/');
}
static u32 custody__hash(const void *fs, const char *path)
{
    u64 fval = (u64)fs;
    u32 h = (u32)(5381ULL ^ (fval >> 4) ^ (fval >> 16));
    while (*path)
    {
        h = ((h << 5) + h) + (u8)custody__lower(*path);
        path++;
    }
    return h % CUSTODY_SETS;
}
void custody__init(void)
{
    if (is_custody_init__)
        return;
    custody_table__ = (struct custody_entry *)malloc_kern(sizeof(struct custody_entry) * CUSTODY_TOTAL);
    if (!custody_table__)
        return;
    memset(custody_table__, 0, sizeof(struct custody_entry) * CUSTODY_TOTAL);
    custody_acc_cnt__ = 0;
    is_custody_init__ = true;
}
int custody__grp(const void *fs, const char *path, u32 *out_ino, struct ext2_inode *out_inode)
{
    if (!path || !is_custody_init__)
        return -err_inval;
    if (strlen(path) >= 256)
        return -err_nametoolong;
    u32 set = custody__hash(fs, path);
    int base = (int)(set * CUSTODY_WAYS);
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int w = 0; w < CUSTODY_WAYS; w++)
    {
        int idx = base + w;
        if (custody_table__[idx].is_valid_ &&
            custody_table__[idx].fs_ == fs &&
            custody__case_eq(custody_table__[idx].path_, path))
        {
            custody_table__[idx].last_acc_ = ++custody_acc_cnt__;
            if (custody_table__[idx].is_negative_)
            {
                spin_unlock_irqrestore(&custody_lock__, flags);
                return 1;
            }
            if (out_ino)
                *out_ino = custody_table__[idx].ino_;
            if (out_inode)
                *out_inode = custody_table__[idx].inode_;
            spin_unlock_irqrestore(&custody_lock__, flags);
            return 0;
        }
    }
    spin_unlock_irqrestore(&custody_lock__, flags);
    return -err_noent;
}
static void custody__put_common(const void *fs, const char *path, u32 ino, const struct ext2_inode *inode, bool is_neg)
{
    if (!path || !is_custody_init__)
        return;
    if (!is_neg && !inode)
        return;
    usize plen = strlen(path);
    if (plen >= 256)
        return;
    u32 set = custody__hash(fs, path);
    int base = (int)(set * CUSTODY_WAYS);
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    int target_idx = -1;
    int free_idx = -1;
    int lru_idx = -1;
    u32 oldest = 0xFFFFFFFFU;
    for (int w = 0; w < CUSTODY_WAYS; w++)
    {
        int idx = base + w;
        if (custody_table__[idx].is_valid_ &&
            custody_table__[idx].fs_ == fs &&
            custody__case_eq(custody_table__[idx].path_, path))
        {
            target_idx = idx;
            break;
        }
        if (!custody_table__[idx].is_valid_)
        {
            if (free_idx < 0)
                free_idx = idx;
            continue;
        }
        if (custody_table__[idx].last_acc_ < oldest)
        {
            oldest = custody_table__[idx].last_acc_;
            lru_idx = idx;
        }
    }
    if (target_idx < 0)
        target_idx = (free_idx >= 0) ? free_idx : ((lru_idx >= 0) ? lru_idx : base);
    custody_table__[target_idx].is_valid_ = true;
    custody_table__[target_idx].is_negative_ = is_neg;
    custody_table__[target_idx].fs_ = fs;
    strncpy(custody_table__[target_idx].path_, path, 255);
    custody_table__[target_idx].path_[255] = '\0';
    custody_table__[target_idx].ino_ = ino;
    if (inode)
        custody_table__[target_idx].inode_ = *inode;
    custody_table__[target_idx].last_acc_ = ++custody_acc_cnt__;
    spin_unlock_irqrestore(&custody_lock__, flags);
}
void custody__insert(const void *fs, const char *path, u32 ino, const struct ext2_inode *inode)
{
    custody__put_common(fs, path, ino, inode, false);
}
void custody__insert_neg(const void *fs, const char *path)
{
    custody__put_common(fs, path, 0, 0, true);
}
void custody__update_ino(const void *fs, u32 ino, const struct ext2_inode *inode)
{
    if (!fs || !inode || ino == 0 || !is_custody_init__ || !custody_table__)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int i = 0; i < CUSTODY_TOTAL; i++)
    {
        if (custody_table__[i].is_valid_ &&
            !custody_table__[i].is_negative_ &&
            custody_table__[i].fs_ == fs &&
            custody_table__[i].ino_ == ino)
        {
            custody_table__[i].inode_ = *inode;
        }
    }
    spin_unlock_irqrestore(&custody_lock__, flags);
}
void custody__inval(const void *fs, const char *path)
{
    if (!path || !is_custody_init__)
        return;
    u32 set = custody__hash(fs, path);
    int base = (int)(set * CUSTODY_WAYS);
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int w = 0; w < CUSTODY_WAYS; w++)
    {
        int idx = base + w;
        if (custody_table__[idx].is_valid_ &&
            custody_table__[idx].fs_ == fs &&
            custody__case_eq(custody_table__[idx].path_, path))
        {
            custody_table__[idx].is_valid_ = false;
            custody_table__[idx].path_[0] = '\0';
        }
    }
    spin_unlock_irqrestore(&custody_lock__, flags);
}
void custody__inval_prefix(const void *fs, const char *prefix)
{
    if (!prefix || !is_custody_init__)
        return;
    usize pre_len = strlen(prefix);
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int i = 0; i < CUSTODY_TOTAL; i++)
    {
        if (custody_table__[i].is_valid_ && custody_table__[i].fs_ == fs)
        {
            if (custody_table__[i].is_negative_ ||
                custody__case_prefix(custody_table__[i].path_, prefix, pre_len))
            {
                custody_table__[i].is_valid_ = false;
                custody_table__[i].path_[0] = '\0';
            }
        }
    }
    spin_unlock_irqrestore(&custody_lock__, flags);
}
void custody__clear(void)
{
    if (!is_custody_init__ || !custody_table__)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    if (!is_custody_init__ || !custody_table__)
    {
        spin_unlock_irqrestore(&custody_lock__, flags);
        return;
    }
    for (int i = 0; i < CUSTODY_TOTAL; i++)
    {
        custody_table__[i].is_valid_ = false;
        custody_table__[i].is_negative_ = false;
        custody_table__[i].fs_ = 0;
        custody_table__[i].path_[0] = '\0';
    }
    spin_unlock_irqrestore(&custody_lock__, flags);
}

// end