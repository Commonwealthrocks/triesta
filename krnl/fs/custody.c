// custody.c
// last updated: 17/11/2026
#include "custody.h"
#include "posix/errno.h"
#include "arch/smp.h"
#include "core/lock.h"
#include "dlib/string.h"
#include "mm/heap.h"
#define CUSTODY_SETS 64
#define CUSTODY_WAYS 4
#define CUSTODY_TOTAL (CUSTODY_SETS * CUSTODY_WAYS)
struct custody_entry
{
    char path_[128];
    u32 ino_;
    struct ext2_inode inode_;
    u32 last_acc_;
    bool is_valid_;
};
static struct custody_entry *custody_table__ = 0;
static u32 custody_acc_cnt__ = 0;
static bool is_custody_init__ = false;
static smp_spinlock_t custody_lock__ = SMP_SPINLOCK_INIT;
static u32 custody__hash(const char *path)
{
    u32 h = 5381;
    while (*path)
    {
        h = ((h << 5) + h) + (u8)*path;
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
    for (int i = 0; i < CUSTODY_TOTAL; i++)
    {
        custody_table__[i].is_valid_ = false;
        custody_table__[i].path_[0] = '\0';
        custody_table__[i].ino_ = 0;
        custody_table__[i].last_acc_ = 0;
    }
    custody_acc_cnt__ = 0;
    is_custody_init__ = true;
}
int custody__grp(const char *path, u32 *out_ino, struct ext2_inode *out_inode)
{
    if (!path || !is_custody_init__)
        return -err_inval;
    if (strlen(path) >= 128)
        return -err_nametoolong;
    u32 set = custody__hash(path);
    int base = (int)(set * CUSTODY_WAYS);
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int w = 0; w < CUSTODY_WAYS; w++)
    {
        int idx = base + w;
        if (custody_table__[idx].is_valid_ && strcmp(custody_table__[idx].path_, path) == 0)
        {
            custody_table__[idx].last_acc_ = ++custody_acc_cnt__;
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
void custody__insert(const char *path, u32 ino, const struct ext2_inode *inode)
{
    if (!path || !inode || !is_custody_init__)
        return;
    usize plen = strlen(path);
    if (plen >= 128)
        return;
    u32 set = custody__hash(path);
    int base = (int)(set * CUSTODY_WAYS);
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int w = 0; w < CUSTODY_WAYS; w++)
    {
        int idx = base + w;
        if (custody_table__[idx].is_valid_ && strcmp(custody_table__[idx].path_, path) == 0)
        {
            custody_table__[idx].ino_ = ino;
            custody_table__[idx].inode_ = *inode;
            custody_table__[idx].last_acc_ = ++custody_acc_cnt__;
            spin_unlock_irqrestore(&custody_lock__, flags);
            return;
        }
    }
    int target_idx = -1;
    for (int w = 0; w < CUSTODY_WAYS; w++)
    {
        int idx = base + w;
        if (!custody_table__[idx].is_valid_)
        {
            target_idx = idx;
            break;
        }
    }
    if (target_idx < 0)
    {
        target_idx = base;
        u32 oldest = custody_table__[base].last_acc_;
        for (int w = 1; w < CUSTODY_WAYS; w++)
        {
            int idx = base + w;
            if (custody_table__[idx].last_acc_ < oldest)
            {
                oldest = custody_table__[idx].last_acc_;
                target_idx = idx;
            }
        }
    }
    custody_table__[target_idx].is_valid_ = true;
    strncpy(custody_table__[target_idx].path_, path, 127);
    custody_table__[target_idx].path_[127] = '\0';
    custody_table__[target_idx].ino_ = ino;
    custody_table__[target_idx].inode_ = *inode;
    custody_table__[target_idx].last_acc_ = ++custody_acc_cnt__;
    spin_unlock_irqrestore(&custody_lock__, flags);
}
void custody__inval(const char *path)
{
    if (!path || !is_custody_init__)
        return;
    u32 set = custody__hash(path);
    int base = (int)(set * CUSTODY_WAYS);
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int w = 0; w < CUSTODY_WAYS; w++)
    {
        int idx = base + w;
        if (custody_table__[idx].is_valid_ && strcmp(custody_table__[idx].path_, path) == 0)
        {
            custody_table__[idx].is_valid_ = false;
            custody_table__[idx].path_[0] = '\0';
        }
    }
    spin_unlock_irqrestore(&custody_lock__, flags);
}
void custody__inval_prefix(const char *prefix)
{
    if (!prefix || !is_custody_init__)
        return;
    usize pre_len = strlen(prefix);
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int i = 0; i < CUSTODY_TOTAL; i++)
    {
        if (custody_table__[i].is_valid_)
        {
            if (strncmp(custody_table__[i].path_, prefix, pre_len) == 0)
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
    irq_flags_t flags;
    spin_lock_irqsave(&custody_lock__, &flags);
    for (int i = 0; i < CUSTODY_TOTAL; i++)
    {
        custody_table__[i].is_valid_ = false;
        custody_table__[i].path_[0] = '\0';
    }
    spin_unlock_irqrestore(&custody_lock__, flags);
}

// end