// ext4_pcache.c
// last updated: 26/12/2026
#include "ext4_internal.h"
#include "posix/errno.h"
#include "core/lock.h"
#include "dlib/string.h"
#include "mm/heap.h"
#define EXT4_PCACHE_SETS 256U
#define EXT4_PCACHE_WAYS 4U
#define EXT4_PCACHE_TOTAL (EXT4_PCACHE_SETS * EXT4_PCACHE_WAYS)
struct ext4_pcache_entry
{
    const struct ext4_fs_info *fs_;
    char path_[256];
    u32 ino_;
    u32 parent_ino_;
    struct ext4_inode inode_;
    u32 last_acc_;
    bool is_valid_;
    bool is_negative_;
    bool is_public_traverse_;
};
static struct ext4_pcache_entry *pcache_tbl__ = 0;
static u32 pcache_acc_cnt__ = 0;
static smp_spinlock_t pcache_lock__ = SMP_SPINLOCK_INIT;
static bool is_pcache_norm_path(const char *path)
{
    if (!path || path[0] != '/')
        return false;
    usize len = strlen(path);
    if (len == 0 || len >= 256U)
        return false;
    if (len > 1U && path[len - 1U] == '/')
        return false;
    for (usize i = 0; i < len; i++)
    {
        if (path[i] == '/' && i + 1U < len && path[i + 1U] == '/')
            return false;
        if (path[i] == '/' && path[i + 1U] == '.')
        {
            if (path[i + 2U] == '\0' || path[i + 2U] == '/')
                return false;
            if (path[i + 2U] == '.' && (path[i + 3U] == '\0' || path[i + 3U] == '/'))
                return false;
        }
    }
    return true;
}
static u32 pcache_hash(const struct ext4_fs_info *fs, const char *path)
{
    u64 fv = (u64)fs;
    u32 h = (u32)(5381ULL ^ (fv >> 4) ^ (fv >> 16));
    while (*path)
    {
        h = ((h << 5) + h) + (u8)(*path);
        path++;
    }
    return h & (EXT4_PCACHE_SETS - 1U);
}
static bool is_pcache_prefix(const char *full, const char *prefix, usize pre_len)
{
    if (pre_len == 1U && prefix[0] == '/')
        return true;
    if (strncmp(full, prefix, pre_len) != 0)
        return false;
    return full[pre_len] == '\0' || full[pre_len] == '/' ||
           (pre_len > 0U && prefix[pre_len - 1U] == '/');
}
static bool is_pcache_ensure_locked(void)
{
    if (pcache_tbl__)
        return true;
    struct ext4_pcache_entry *tbl = (struct ext4_pcache_entry *)malloc_kern(sizeof(struct ext4_pcache_entry) * EXT4_PCACHE_TOTAL);
    if (!tbl)
        return false;
    memset(tbl, 0, sizeof(struct ext4_pcache_entry) * EXT4_PCACHE_TOTAL);
    pcache_tbl__ = tbl;
    pcache_acc_cnt__ = 0;
    return true;
}
int ext4__pcache_lookup(const struct ext4_fs_info *fs, const char *path, bool is_require_public, u32 *out_ino, u32 *out_parent_ino, struct ext4_inode *out_in)
{
    if (!fs || !is_pcache_norm_path(path))
        return -err_noent;
    u32 set = pcache_hash(fs, path);
    u32 base = set * EXT4_PCACHE_WAYS;
    irq_flags_t flags;
    spin_lock_irqsave(&pcache_lock__, &flags);
    if (!pcache_tbl__)
    {
        spin_unlock_irqrestore(&pcache_lock__, flags);
        return -err_noent;
    }
    for (u32 w = 0; w < EXT4_PCACHE_WAYS; w++)
    {
        struct ext4_pcache_entry *e = &pcache_tbl__[base + w];
        if (!e->is_valid_ || e->fs_ != fs || strcmp(e->path_, path) != 0)
            continue;
        if (is_require_public && !e->is_public_traverse_)
        {
            spin_unlock_irqrestore(&pcache_lock__, flags);
            return -err_noent;
        }
        e->last_acc_ = ++pcache_acc_cnt__;
        if (e->is_negative_)
        {
            spin_unlock_irqrestore(&pcache_lock__, flags);
            return 1;
        }
        if (out_ino)
            *out_ino = e->ino_;
        if (out_parent_ino)
            *out_parent_ino = e->parent_ino_;
        if (out_in)
            *out_in = e->inode_;
        spin_unlock_irqrestore(&pcache_lock__, flags);
        return 0;
    }
    spin_unlock_irqrestore(&pcache_lock__, flags);
    return -err_noent;
}
static void pcache_store(const struct ext4_fs_info *fs, const char *path, u32 ino, u32 parent_ino, const struct ext4_inode *in, bool is_neg, bool is_public_traverse)
{
    if (!fs || !is_pcache_norm_path(path))
        return;
    if (!is_neg && !in)
        return;
    u32 set = pcache_hash(fs, path);
    u32 base = set * EXT4_PCACHE_WAYS;
    irq_flags_t flags;
    spin_lock_irqsave(&pcache_lock__, &flags);
    if (!is_pcache_ensure_locked())
    {
        spin_unlock_irqrestore(&pcache_lock__, flags);
        return;
    }
    int target = -1;
    int free_idx = -1;
    int lru_idx = (int)base;
    u32 oldest = 0xFFFFFFFFU;
    for (u32 w = 0; w < EXT4_PCACHE_WAYS; w++)
    {
        int idx = (int)(base + w);
        struct ext4_pcache_entry *e = &pcache_tbl__[idx];
        if (e->is_valid_ && e->fs_ == fs && strcmp(e->path_, path) == 0)
        {
            target = idx;
            break;
        }
        if (!e->is_valid_)
        {
            if (free_idx < 0)
                free_idx = idx;
            continue;
        }
        if (e->last_acc_ <= oldest)
        {
            oldest = e->last_acc_;
            lru_idx = idx;
        }
    }
    if (target < 0)
        target = (free_idx >= 0) ? free_idx : lru_idx;
    struct ext4_pcache_entry *dst = &pcache_tbl__[target];
    dst->fs_ = fs;
    strncpy(dst->path_, path, sizeof(dst->path_) - 1U);
    dst->path_[sizeof(dst->path_) - 1U] = '\0';
    dst->ino_ = ino;
    dst->parent_ino_ = parent_ino;
    if (in)
        dst->inode_ = *in;
    dst->last_acc_ = ++pcache_acc_cnt__;
    dst->is_valid_ = true;
    dst->is_negative_ = is_neg;
    dst->is_public_traverse_ = is_public_traverse;
    spin_unlock_irqrestore(&pcache_lock__, flags);
}
void ext4__pcache_insert(const struct ext4_fs_info *fs, const char *path, u32 ino, u32 parent_ino, const struct ext4_inode *in, bool is_public_traverse)
{
    pcache_store(fs, path, ino, parent_ino, in, false, is_public_traverse);
}
void ext4__pcache_insert_neg(const struct ext4_fs_info *fs, const char *path, bool is_public_traverse)
{
    pcache_store(fs, path, 0, 0, 0, true, is_public_traverse);
}
void ext4__pcache_update_ino(const struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in)
{
    if (!fs || !in || ino == 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&pcache_lock__, &flags);
    if (!pcache_tbl__)
    {
        spin_unlock_irqrestore(&pcache_lock__, flags);
        return;
    }
    for (u32 i = 0; i < EXT4_PCACHE_TOTAL; i++)
    {
        struct ext4_pcache_entry *e = &pcache_tbl__[i];
        if (e->is_valid_ && !e->is_negative_ && e->fs_ == fs && e->ino_ == ino)
            e->inode_ = *in;
    }
    spin_unlock_irqrestore(&pcache_lock__, flags);
}
void ext4__pcache_inval_prefix(const struct ext4_fs_info *fs, const char *prefix)
{
    if (!fs || !prefix)
        return;
    usize pre_len = strlen(prefix);
    while (pre_len > 1U && prefix[pre_len - 1U] == '/')
        pre_len--;
    irq_flags_t flags;
    spin_lock_irqsave(&pcache_lock__, &flags);
    if (!pcache_tbl__)
    {
        spin_unlock_irqrestore(&pcache_lock__, flags);
        return;
    }
    for (u32 i = 0; i < EXT4_PCACHE_TOTAL; i++)
    {
        struct ext4_pcache_entry *e = &pcache_tbl__[i];
        if (e->is_valid_ && e->fs_ == fs)
        {
            if (e->is_negative_ || is_pcache_prefix(e->path_, prefix, pre_len))
            {
                e->is_valid_ = false;
                e->path_[0] = '\0';
            }
        }
    }
    spin_unlock_irqrestore(&pcache_lock__, flags);
}
void ext4__pcache_inval_fs(const struct ext4_fs_info *fs)
{
    if (!fs)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&pcache_lock__, &flags);
    if (!pcache_tbl__)
    {
        spin_unlock_irqrestore(&pcache_lock__, flags);
        return;
    }
    for (u32 i = 0; i < EXT4_PCACHE_TOTAL; i++)
    {
        if (pcache_tbl__[i].is_valid_ && pcache_tbl__[i].fs_ == fs)
        {
            pcache_tbl__[i].is_valid_ = false;
            pcache_tbl__[i].path_[0] = '\0';
        }
    }
    spin_unlock_irqrestore(&pcache_lock__, flags);
}
bool is_ext4_canon_cached(struct vfs_mount *mount, const char *rel_path, bool is_follow_last)
{
    if (!mount || !mount->fs_data_ || !rel_path || rel_path[0] != '/')
        return false;
    if (rel_path[1] == '\0')
        return true;
    struct ext4_fs_info *fs = (struct ext4_fs_info *)mount->fs_data_;
    bool is_req_pub = (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0);
    struct ext4_inode in;
    if (ext4__pcache_lookup(fs, rel_path, is_req_pub, 0, 0, &in) != 0)
        return false;
    if (is_follow_last && (in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFLNK)
        return false;
    return true;
}
int ext4__pcache_shrink(void)
{
    struct ext4_pcache_entry *tbl = 0;
    irq_flags_t flags = irq_save();
    if (!smp__trylock(&pcache_lock__))
    {
        irq_restore(flags);
        return 0;
    }
    tbl = pcache_tbl__;
    pcache_tbl__ = 0;
    pcache_acc_cnt__ = 0;
    spin_unlock_irqrestore(&pcache_lock__, flags);
    if (!tbl)
        return 0;
    mfree_kern(tbl);
    usize bytes = sizeof(struct ext4_pcache_entry) * EXT4_PCACHE_TOTAL;
    return (int)((bytes + 4095U) / 4096U);
}

// end