// flock.c
// last updated: 26/12/2026
#include "fs/flock.h"
#include "core/lock.h"
#include "core/task.h"
#include "core/wait.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "posix/errno.h"
#define FLOCK_EOF 0x7FFFFFFFFFFFFFFFULL
#define FLOCK_MAX_GLOBAL 2048
#define FLOCK_MAX_PER_TGID 256
struct flock_key
{
    u32 dev_;
    u32 ino_;
    u64 path_hash_;
    char path_[256];
};
struct bsd_flock_entry
{
    struct flock_key key_;
    struct vfs_node *owner_node_;
    int type_;
    struct bsd_flock_entry *next_;
};
struct posix_flock_entry
{
    struct flock_key key_;
    int owner_tgid_;
    i16 type_;
    u64 start_;
    u64 end_;
    struct posix_flock_entry *next_;
};
static smp_spinlock_t flock_lock__ = SMP_SPINLOCK_INIT;
static struct wait_queue flock_wq__ = {0, 0};
static struct bsd_flock_entry *bsd_locks__ = 0;
static struct posix_flock_entry *posix_locks__ = 0;
static int bsd_lock_cnt__ = 0;
static int posix_lock_cnt__ = 0;
// locked: caller holds flock_lock__ ->
static int count_tgid_posix_locks__(int tgid)
{
    int cnt = 0;
    for (struct posix_flock_entry *e = posix_locks__; e; e = e->next_)
    {
        if (e->owner_tgid_ == tgid)
            cnt++;
    }
    return cnt;
}
static u64 flock__hash_path(const char *s)
{
    u64 h = 14695981039346656037ULL;
    while (s && *s)
    {
        h ^= (u8)(*s++);
        h *= 1099511628211ULL;
    }
    return h;
}
static void flock__build_key(struct vfs_node *node, struct flock_key *out_key)
{
    out_key->dev_ = node->dev_;
    out_key->ino_ = node->inode_;
    if (node->inode_ != 0)
    {
        out_key->path_hash_ = 0;
        out_key->path_[0] = '\0';
    }
    else if (node->vfs_path_ && node->vfs_path_[0] != '\0')
    {
        out_key->path_hash_ = flock__hash_path(node->vfs_path_);
        strncpy(out_key->path_, node->vfs_path_, sizeof(out_key->path_) - 1);
        out_key->path_[sizeof(out_key->path_) - 1] = '\0';
    }
    else
    {
        out_key->path_hash_ = (u64)node;
        out_key->path_[0] = '\0';
    }
}
static bool is_flock_same_key(const struct flock_key *a, const struct flock_key *b)
{
    if (a->dev_ != b->dev_)
        return false;
    if (a->ino_ != 0 || b->ino_ != 0)
        return (a->ino_ != 0 && a->ino_ == b->ino_);
    if (a->path_hash_ != b->path_hash_)
        return false;
    return strcmp(a->path_, b->path_) == 0;
}
static bool is_flock_overlap(u64 a_start, u64 a_end, u64 b_start, u64 b_end)
{
    return (a_start <= b_end && b_start <= a_end);
}
static bool is_bsd_conflict_locked(const struct flock_key *key, struct vfs_node *owner, int req_type)
{
    for (struct bsd_flock_entry *e = bsd_locks__; e; e = e->next_)
    {
        if (e->owner_node_ == owner)
            continue;
        if (!is_flock_same_key(&e->key_, key))
            continue;
        if (req_type == FLOCK_LOCK_EX || e->type_ == FLOCK_LOCK_EX)
            return true;
    }
    return false;
}
static bool is_bsd_drop_owner_locked(struct vfs_node *owner)
{
    bool was_removed = false;
    struct bsd_flock_entry **pp = &bsd_locks__;
    while (*pp)
    {
        struct bsd_flock_entry *cur = *pp;
        if (cur->owner_node_ == owner)
        {
            *pp = cur->next_;
            mfree_kern(cur);
            if (bsd_lock_cnt__ > 0)
                bsd_lock_cnt__--;
            was_removed = true;
            continue;
        }
        pp = &cur->next_;
    }
    return was_removed;
}
int flock__bsd(struct vfs_node *node, int op)
{
    if (!node)
        return -err_badf;
    int base = op & ~FLOCK_LOCK_NB;
    bool is_nb = (op & FLOCK_LOCK_NB) != 0;
    if (base != FLOCK_LOCK_SH && base != FLOCK_LOCK_EX && base != FLOCK_LOCK_UN)
        return -err_inval;
    struct flock_key key;
    flock__build_key(node, &key);
    if (base == FLOCK_LOCK_UN)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&flock_lock__, &flags);
        bool was_removed = is_bsd_drop_owner_locked(node);
        spin_unlock_irqrestore(&flock_lock__, flags);
        if (was_removed)
            wq__wake_all(&flock_wq__);
        return 0;
    }
    for (;;)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&flock_lock__, &flags);
        struct bsd_flock_entry *mine = 0;
        for (struct bsd_flock_entry *e = bsd_locks__; e; e = e->next_)
        {
            if (e->owner_node_ == node)
            {
                mine = e;
                break;
            }
        }
        if (mine && mine->type_ == base)
        {
            spin_unlock_irqrestore(&flock_lock__, flags);
            return 0;
        }
        if (!is_bsd_conflict_locked(&key, node, base))
        {
            bool should_wake = false;
            if (mine)
            {
                if (mine->type_ == FLOCK_LOCK_EX && base == FLOCK_LOCK_SH)
                    should_wake = true;
                mine->type_ = base;
            }
            else
            {
                if (bsd_lock_cnt__ >= FLOCK_MAX_GLOBAL)
                {
                    spin_unlock_irqrestore(&flock_lock__, flags);
                    return -err_nolck;
                }
                struct bsd_flock_entry *ne = (struct bsd_flock_entry *)malloc_kern(sizeof(struct bsd_flock_entry));
                if (!ne)
                {
                    spin_unlock_irqrestore(&flock_lock__, flags);
                    return -err_nomem;
                }
                ne->key_ = key;
                ne->owner_node_ = node;
                ne->type_ = base;
                ne->next_ = bsd_locks__;
                bsd_locks__ = ne;
                bsd_lock_cnt__++;
            }
            spin_unlock_irqrestore(&flock_lock__, flags);
            if (should_wake)
                wq__wake_all(&flock_wq__);
            return 0;
        }
        if (is_nb)
        {
            spin_unlock_irqrestore(&flock_lock__, flags);
            return -err_again;
        }
        // drop existing lock on blocking upgrade to avoid ab/ba deadlock
        bool was_dropped = false;
        if (mine)
            was_dropped = is_bsd_drop_owner_locked(node);
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&flock_lock__, flags);
            if (was_dropped)
                wq__wake_all(&flock_wq__);
            return -err_intr;
        }
        if (was_dropped)
        {
            spin_unlock_irqrestore(&flock_lock__, flags);
            wq__wake_all(&flock_wq__);
            continue;
        }
        wq__sleep_unlock(&flock_wq__, &flock_lock__, &flags);
        spin_unlock_irqrestore(&flock_lock__, flags);
    }
}
static int flock__resolve_range(struct vfs_node *node, const struct kflock *fl, u64 *out_start, u64 *out_end)
{
    i64 base = 0;
    if (fl->l_whence_ == SEEK_SET)
        base = 0;
    else if (fl->l_whence_ == SEEK_CUR)
        base = (i64)node->position_;
    else if (fl->l_whence_ == SEEK_END)
        base = (i64)node->size_;
    else
        return -err_inval;
    i64 raw_start = 0;
    if (__builtin_add_overflow(base, fl->l_start_, &raw_start))
        return -err_inval;
    i64 s = 0;
    u64 e = 0;
    if (fl->l_len_ > 0)
    {
        s = raw_start;
        if (s < 0)
            return -err_inval;
        u64 span = (u64)fl->l_len_ - 1ULL;
        e = ((u64)s > FLOCK_EOF - span) ? FLOCK_EOF : ((u64)s + span);
    }
    else if (fl->l_len_ == 0)
    {
        s = raw_start;
        if (s < 0)
            return -err_inval;
        e = FLOCK_EOF;
    }
    else
    {
        if (__builtin_add_overflow(raw_start, fl->l_len_, &s))
            return -err_inval;
        if (s < 0 || raw_start <= 0)
            return -err_inval;
        e = (u64)(raw_start - 1);
    }
    *out_start = (u64)s;
    *out_end = e;
    return 0;
}
static bool is_posix_punch_locked(const struct flock_key *key, int tgid, u64 start, u64 end, int *out_err)
{
    bool was_changed = false;
    if (out_err)
        *out_err = 0;
    struct posix_flock_entry **pp = &posix_locks__;
    while (*pp)
    {
        struct posix_flock_entry *cur = *pp;
        if (cur->owner_tgid_ != tgid || !is_flock_same_key(&cur->key_, key) ||
            !is_flock_overlap(cur->start_, cur->end_, start, end))
        {
            pp = &cur->next_;
            continue;
        }
        was_changed = true;
        if (cur->start_ >= start && cur->end_ <= end)
        {
            *pp = cur->next_;
            mfree_kern(cur);
            if (posix_lock_cnt__ > 0)
                posix_lock_cnt__--;
            continue;
        }
        if (cur->start_ < start && cur->end_ > end)
        {
            if (posix_lock_cnt__ >= FLOCK_MAX_GLOBAL || count_tgid_posix_locks__(tgid) >= FLOCK_MAX_PER_TGID)
            {
                if (out_err)
                    *out_err = -err_nomem;
                return was_changed;
            }
            struct posix_flock_entry *right = (struct posix_flock_entry *)malloc_kern(sizeof(struct posix_flock_entry));
            if (!right)
            {
                if (out_err)
                    *out_err = -err_nomem;
                return was_changed;
            }
            *right = *cur;
            right->start_ = end + 1ULL;
            cur->end_ = start - 1ULL;
            right->next_ = cur->next_;
            cur->next_ = right;
            posix_lock_cnt__++;
            pp = &right->next_;
            continue;
        }
        if (cur->start_ < start)
        {
            cur->end_ = start - 1ULL;
            pp = &cur->next_;
        }
        else
        {
            cur->start_ = end + 1ULL;
            pp = &cur->next_;
        }
    }
    return was_changed;
}
static void flock__posix_coalesce_one_locked(struct posix_flock_entry *ne)
{
    if (!ne)
        return;
    struct posix_flock_entry **pp = &posix_locks__;
    while (*pp)
    {
        struct posix_flock_entry *b = *pp;
        if (b != ne && b->owner_tgid_ == ne->owner_tgid_ && b->type_ == ne->type_ && is_flock_same_key(&b->key_, &ne->key_))
        {
            bool is_touch = (ne->end_ != FLOCK_EOF && ne->end_ + 1ULL >= b->start_ && b->start_ >= ne->start_) || (b->end_ != FLOCK_EOF && b->end_ + 1ULL >= ne->start_ && ne->start_ >= b->start_) || is_flock_overlap(ne->start_, ne->end_, b->start_, b->end_);
            if (is_touch)
            {
                if (b->start_ < ne->start_)
                    ne->start_ = b->start_;
                if (b->end_ > ne->end_)
                    ne->end_ = b->end_;
                *pp = b->next_;
                mfree_kern(b);
                if (posix_lock_cnt__ > 0)
                    posix_lock_cnt__--;
                continue;
            }
        }
        pp = &b->next_;
    }
}
int flock__posix(struct vfs_node *node, int cmd, struct kflock *fl)
{
    if (!node)
        return -err_badf;
    if (!fl)
        return -err_fault;
    if (fl->l_type_ != F_RDLCK && fl->l_type_ != F_WRLCK && fl->l_type_ != F_UNLCK)
        return -err_inval;
    u64 start = 0;
    u64 end = 0;
    int rrc = flock__resolve_range(node, fl, &start, &end);
    if (rrc < 0)
        return rrc;
    int my_tgid = cur_task ? (cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_) : 0;
    struct flock_key key;
    flock__build_key(node, &key);
    if (cmd == F_GETLK)
    {
        if (fl->l_type_ == F_UNLCK)
            return -err_inval;
        irq_flags_t flags;
        spin_lock_irqsave(&flock_lock__, &flags);
        struct posix_flock_entry *blocker = 0;
        for (struct posix_flock_entry *e = posix_locks__; e; e = e->next_)
        {
            if (e->owner_tgid_ == my_tgid || !is_flock_same_key(&e->key_, &key))
                continue;
            if (!is_flock_overlap(e->start_, e->end_, start, end))
                continue;
            if (fl->l_type_ == F_WRLCK || e->type_ == F_WRLCK)
            {
                blocker = e;
                break;
            }
        }
        if (blocker)
        {
            fl->l_type_ = blocker->type_;
            fl->l_whence_ = SEEK_SET;
            fl->l_start_ = (i64)blocker->start_;
            fl->l_len_ = (blocker->end_ == FLOCK_EOF) ? 0 : (i64)(blocker->end_ - blocker->start_ + 1ULL);
            fl->l_pid_ = blocker->owner_tgid_;
        }
        else
        {
            fl->l_type_ = F_UNLCK;
        }
        spin_unlock_irqrestore(&flock_lock__, flags);
        return 0;
    }
    if (cmd != F_SETLK && cmd != F_SETLKW)
        return -err_inval;
    u32 acc = node->flags_ & 3U;
    if (fl->l_type_ == F_RDLCK && acc == O_WRONLY)
        return -err_badf;
    if (fl->l_type_ == F_WRLCK && acc == O_RDONLY)
        return -err_badf;
    if (fl->l_type_ == F_UNLCK)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&flock_lock__, &flags);
        int perr = 0;
        bool was_changed = is_posix_punch_locked(&key, my_tgid, start, end, &perr);
        spin_unlock_irqrestore(&flock_lock__, flags);
        if (was_changed)
            wq__wake_all(&flock_wq__);
        return perr;
    }
    for (;;)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&flock_lock__, &flags);
        bool has_conflict = false;
        for (struct posix_flock_entry *e = posix_locks__; e; e = e->next_)
        {
            if (e->owner_tgid_ == my_tgid || !is_flock_same_key(&e->key_, &key))
                continue;
            if (!is_flock_overlap(e->start_, e->end_, start, end))
                continue;
            if (fl->l_type_ == F_WRLCK || e->type_ == F_WRLCK)
            {
                has_conflict = true;
                break;
            }
        }
        if (!has_conflict)
        {
            if (posix_lock_cnt__ >= FLOCK_MAX_GLOBAL || count_tgid_posix_locks__(my_tgid) >= FLOCK_MAX_PER_TGID)
            {
                spin_unlock_irqrestore(&flock_lock__, flags);
                return -err_nolck;
            }
            struct posix_flock_entry *ne = (struct posix_flock_entry *)malloc_kern(sizeof(struct posix_flock_entry));
            if (!ne)
            {
                spin_unlock_irqrestore(&flock_lock__, flags);
                return -err_nomem;
            }
            int perr = 0;
            bool was_changed = is_posix_punch_locked(&key, my_tgid, start, end, &perr);
            if (perr < 0)
            {
                spin_unlock_irqrestore(&flock_lock__, flags);
                mfree_kern(ne);
                return perr;
            }
            ne->key_ = key;
            ne->owner_tgid_ = my_tgid;
            ne->type_ = fl->l_type_;
            ne->start_ = start;
            ne->end_ = end;
            ne->next_ = posix_locks__;
            posix_locks__ = ne;
            posix_lock_cnt__++;
            flock__posix_coalesce_one_locked(ne);
            spin_unlock_irqrestore(&flock_lock__, flags);
            if (was_changed)
                wq__wake_all(&flock_wq__);
            return 0;
        }
        if (cmd == F_SETLK)
        {
            spin_unlock_irqrestore(&flock_lock__, flags);
            return -err_again;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&flock_lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&flock_wq__, &flock_lock__, &flags);
        spin_unlock_irqrestore(&flock_lock__, flags);
    }
}
void flock__on_node_release(struct vfs_node *node)
{
    if (!node)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&flock_lock__, &flags);
    bool was_removed = is_bsd_drop_owner_locked(node);
    spin_unlock_irqrestore(&flock_lock__, flags);
    if (was_removed)
        wq__wake_all(&flock_wq__);
}
void flock__on_fd_close(struct vfs_node *node, int tgid)
{
    if (!node || tgid <= 0)
        return;
    struct flock_key key;
    flock__build_key(node, &key);
    irq_flags_t flags;
    spin_lock_irqsave(&flock_lock__, &flags);
    bool was_removed = false;
    struct posix_flock_entry **pp = &posix_locks__;
    while (*pp)
    {
        struct posix_flock_entry *cur = *pp;
        if (cur->owner_tgid_ == tgid && is_flock_same_key(&cur->key_, &key))
        {
            *pp = cur->next_;
            mfree_kern(cur);
            if (posix_lock_cnt__ > 0)
                posix_lock_cnt__--;
            was_removed = true;
            continue;
        }
        pp = &cur->next_;
    }
    spin_unlock_irqrestore(&flock_lock__, flags);
    if (was_removed)
        wq__wake_all(&flock_wq__);
}
void flock__on_tgid_exit(int tgid)
{
    if (tgid <= 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&flock_lock__, &flags);
    bool was_removed = false;
    struct posix_flock_entry **pp = &posix_locks__;
    while (*pp)
    {
        struct posix_flock_entry *cur = *pp;
        if (cur->owner_tgid_ == tgid)
        {
            *pp = cur->next_;
            mfree_kern(cur);
            if (posix_lock_cnt__ > 0)
                posix_lock_cnt__--;
            was_removed = true;
            continue;
        }
        pp = &cur->next_;
    }
    spin_unlock_irqrestore(&flock_lock__, flags);
    if (was_removed)
        wq__wake_all(&flock_wq__);
}
u64 sys_flock_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int fd = (int)arg1;
    int op = (int)arg2;
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return (u64)-err_badf;
    int rc = flock__bsd(node, op);
    vfs__rel_node(node);
    return (u64)rc;
}

// end