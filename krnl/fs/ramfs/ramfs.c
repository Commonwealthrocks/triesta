// ramfs.c
// last updated: 27/12/2026
#include "fs/ramfs.h"
#include "posix/errno.h"
#include "core/lock.h"
#include "core/task.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "mm/pmm.h"
#define RAMFS_MAX_NODES 16384
#define RAMFS_MAX_DENTRIES 32768
#define RAMFS_DENTRY_BUCKETS 16384U
#define RAMFS_CHUNK_PAGES 256U
#define RAMFS_MAX_CHUNKS 256U
#define RAMFS_MAX_BYTES (256ULL * 1024ULL * 1024ULL)
#define RAMFS_MAX_SYMLINK_DEPTH 40
struct ramfs_inode
{
    bool is_used_;
    bool is_dir_;
    bool is_symlink_;
    int parent_dir_ino_;
    u32 size_;
    u32 cap_;
    u8 *data_;
    u8 ***chunks_;
    u16 chunk_cap_;
    u32 mode_;
    u32 flags_;
    u32 uid_;
    u32 gid_;
    u32 mtime_;
    u32 nlink_;
    int open_refs_;
    i32 child_head_;
};
struct ramfs_dentry
{
    bool is_used_;
    char name_[256];
    int parent_ino_;
    int ino_idx_;
    i32 hash_next_;
    i32 sib_next_;
};
static struct ramfs_inode *ramfs_inodes__ = 0;
static struct ramfs_dentry *ramfs_dentries__ = 0;
static i32 ramfs_dentry_buckets__[RAMFS_DENTRY_BUCKETS];
static i32 ramfs_dentry_free__ = -1;
static char *ramfs_path_scratch__ = 0;
static bool is_ramfs_init__ = false;
static u64 ramfs_total_bytes__ = 0;
static smp_spinlock_t ramfs_lock__ = SMP_SPINLOCK_INIT;
static inline u32 ramfs_hash_dentry(int parent_ino, const char *name)
{
    u32 h = (u32)parent_ino * 0x9E3779B9U ^ 2166136261U;
    while (*name)
    {
        h ^= (u8)(*name++);
        h *= 16777619U;
    }
    h ^= (h >> 16);
    return h & (RAMFS_DENTRY_BUCKETS - 1U);
}
static bool is_ramfs_in_group__(u32 gid)
{
    if (!cur_task)
        return false;
    if ((u32)cur_task->egid_ == gid)
        return true;
    int ng = cur_task->ngroups_;
    if (ng > TASK_MAX_GROUPS)
        ng = TASK_MAX_GROUPS;
    for (int i = 0; i < ng; i++)
    {
        if (cur_task->groups_[i] == gid)
            return true;
    }
    return false;
}
static int ramfs__check_perm__(int ino_idx, int flags)
{
    if (ino_idx < 0 || ino_idx >= RAMFS_MAX_NODES || !ramfs_inodes__[ino_idx].is_used_)
        return -err_noent;
    if (!cur_task || !cur_task->is_ring3_ || cur_task->euid_ == 0)
        return 0;
    if ((flags & 3) == 3)
        return -err_inval;
    u32 mode = ramfs_inodes__[ino_idx].mode_;
    u32 perms;
    if ((u32)cur_task->euid_ == ramfs_inodes__[ino_idx].uid_)
        perms = (mode >> 6) & 7;
    else if (is_ramfs_in_group__(ramfs_inodes__[ino_idx].gid_))
        perms = (mode >> 3) & 7;
    else
        perms = mode & 7;
    int acc = flags & 3;
    int req = 0;
    if (acc == O_RDONLY || acc == O_RDWR)
        req |= 04;
    if (acc == O_WRONLY || acc == O_RDWR || (flags & O_TRUNC))
        req |= 02;
    if ((perms & (u32)req) != (u32)req)
        return -err_acces;
    return 0;
}
static int ramfs__check_dir_exec__(int ino_idx)
{
    if (ino_idx < 0 || ino_idx >= RAMFS_MAX_NODES || !ramfs_inodes__[ino_idx].is_used_)
        return -err_noent;
    if (!cur_task || !cur_task->is_ring3_ || cur_task->euid_ == 0)
        return 0;
    u32 mode = ramfs_inodes__[ino_idx].mode_;
    u32 perms;
    if ((u32)cur_task->euid_ == ramfs_inodes__[ino_idx].uid_)
        perms = (mode >> 6) & 7;
    else if (is_ramfs_in_group__(ramfs_inodes__[ino_idx].gid_))
        perms = (mode >> 3) & 7;
    else
        perms = mode & 7;
    return (perms & 01) ? 0 : -err_acces;
}
static int ramfs__check_sticky__(int parent_ino, int target_ino)
{
    if (parent_ino < 0 || target_ino < 0)
        return 0;
    if (!cur_task || !cur_task->is_ring3_ || cur_task->euid_ == 0)
        return 0;
    if (ramfs_inodes__[parent_ino].mode_ & 01000)
    {
        if ((u32)cur_task->euid_ != ramfs_inodes__[parent_ino].uid_ &&
            (u32)cur_task->euid_ != ramfs_inodes__[target_ino].uid_)
            return -err_acces;
    }
    return 0;
}
static void ramfs__free_file_pages__(struct ramfs_inode *e)
{
    if (e->chunks_)
    {
        for (u16 c = 0; c < e->chunk_cap_; c++)
        {
            if (!e->chunks_[c])
                continue;
            for (u32 p = 0; p < RAMFS_CHUNK_PAGES; p++)
            {
                if (e->chunks_[c][p])
                {
                    pmm__mfree_page(e->chunks_[c][p]);
                    e->chunks_[c][p] = 0;
                    if (ramfs_total_bytes__ >= PAGE_SIZE)
                        ramfs_total_bytes__ -= PAGE_SIZE;
                    if (e->cap_ >= PAGE_SIZE)
                        e->cap_ -= PAGE_SIZE;
                }
            }
            u64 tbl_bytes = (u64)RAMFS_CHUNK_PAGES * sizeof(u8 *);
            if (ramfs_total_bytes__ >= tbl_bytes)
                ramfs_total_bytes__ -= tbl_bytes;
            mfree_kern(e->chunks_[c]);
            e->chunks_[c] = 0;
        }
        u64 dir_bytes = (u64)e->chunk_cap_ * sizeof(u8 **);
        if (ramfs_total_bytes__ >= dir_bytes)
            ramfs_total_bytes__ -= dir_bytes;
        mfree_kern(e->chunks_);
        e->chunks_ = 0;
    }
    e->chunk_cap_ = 0;
    if (e->cap_ > 0 && ramfs_total_bytes__ >= e->cap_)
        ramfs_total_bytes__ -= e->cap_;
    if (e->data_)
    {
        mfree_kern(e->data_);
        e->data_ = 0;
    }
    e->cap_ = 0;
}
static u8 *ramfs__fetch_page__(struct ramfs_inode *e, u32 pg_idx, bool is_alloc, int *out_err)
{
    u32 c = pg_idx / RAMFS_CHUNK_PAGES;
    u32 p = pg_idx % RAMFS_CHUNK_PAGES;
    if (c >= RAMFS_MAX_CHUNKS)
    {
        if (out_err)
            *out_err = -err_nospc;
        return 0;
    }
    if (!is_alloc)
    {
        if (!e->chunks_ || c >= e->chunk_cap_ || !e->chunks_[c])
            return 0;
        return e->chunks_[c][p];
    }
    if (!e->chunks_ || c >= e->chunk_cap_)
    {
        u16 new_cc = e->chunk_cap_ ? e->chunk_cap_ : 4U;
        while ((u32)new_cc <= c)
            new_cc = (u16)(new_cc * 2U);
        if ((u32)new_cc > RAMFS_MAX_CHUNKS)
            new_cc = (u16)RAMFS_MAX_CHUNKS;
        u64 add_dir_bytes = (u64)(new_cc - e->chunk_cap_) * sizeof(u8 **);
        if (ramfs_total_bytes__ + add_dir_bytes > RAMFS_MAX_BYTES)
        {
            if (out_err)
                *out_err = -err_nospc;
            return 0;
        }
        u8 ***new_chunks = (u8 ***)malloc_kern((usize)new_cc * sizeof(u8 **));
        if (!new_chunks)
        {
            if (out_err)
                *out_err = -err_nomem;
            return 0;
        }
        memset(new_chunks, 0, (usize)new_cc * sizeof(u8 **));
        if (e->chunks_ && e->chunk_cap_ > 0)
        {
            memcpy(new_chunks, e->chunks_, (usize)e->chunk_cap_ * sizeof(u8 **));
            mfree_kern(e->chunks_);
        }
        e->chunks_ = new_chunks;
        e->chunk_cap_ = new_cc;
        ramfs_total_bytes__ += add_dir_bytes;
    }
    if (!e->chunks_[c])
    {
        u64 tbl_bytes = (u64)RAMFS_CHUNK_PAGES * sizeof(u8 *);
        if (ramfs_total_bytes__ + tbl_bytes > RAMFS_MAX_BYTES)
        {
            if (out_err)
                *out_err = -err_nospc;
            return 0;
        }
        u8 **tbl = (u8 **)malloc_kern((usize)tbl_bytes);
        if (!tbl)
        {
            if (out_err)
                *out_err = -err_nomem;
            return 0;
        }
        memset(tbl, 0, (usize)tbl_bytes);
        e->chunks_[c] = tbl;
        ramfs_total_bytes__ += tbl_bytes;
    }
    if (!e->chunks_[c][p])
    {
        if (ramfs_total_bytes__ + PAGE_SIZE > RAMFS_MAX_BYTES)
        {
            if (out_err)
                *out_err = -err_nospc;
            return 0;
        }
        u8 *pg = (u8 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
        if (!pg)
        {
            if (out_err)
                *out_err = -err_nomem;
            return 0;
        }
        e->chunks_[c][p] = pg;
        e->cap_ += PAGE_SIZE;
        ramfs_total_bytes__ += PAGE_SIZE;
    }
    return e->chunks_[c][p];
}
static void ramfs__free_inode_storage__(int ino_idx)
{
    struct ramfs_inode *e = &ramfs_inodes__[ino_idx];
    ramfs__free_file_pages__(e);
    e->size_ = 0;
    e->is_used_ = false;
    e->is_dir_ = false;
    e->is_symlink_ = false;
    e->nlink_ = 0;
    e->open_refs_ = 0;
}
static void ramfs__init__(void)
{
    if (is_ramfs_init__)
        return;
    ramfs_inodes__ = (struct ramfs_inode *)malloc_kern(sizeof(struct ramfs_inode) * RAMFS_MAX_NODES);
    ramfs_dentries__ = (struct ramfs_dentry *)malloc_kern(sizeof(struct ramfs_dentry) * RAMFS_MAX_DENTRIES);
    ramfs_path_scratch__ = (char *)malloc_kern((usize)VFS_PATH_MAX * 3U);
    if (!ramfs_inodes__ || !ramfs_dentries__ || !ramfs_path_scratch__)
    {
        if (ramfs_inodes__)
            mfree_kern(ramfs_inodes__);
        if (ramfs_dentries__)
            mfree_kern(ramfs_dentries__);
        if (ramfs_path_scratch__)
            mfree_kern(ramfs_path_scratch__);
        ramfs_inodes__ = 0;
        ramfs_dentries__ = 0;
        ramfs_path_scratch__ = 0;
        return;
    }
    memset(ramfs_inodes__, 0, sizeof(struct ramfs_inode) * RAMFS_MAX_NODES);
    for (int i = 0; i < RAMFS_MAX_NODES; i++)
        ramfs_inodes__[i].child_head_ = -1;
    for (u32 b = 0; b < RAMFS_DENTRY_BUCKETS; b++)
        ramfs_dentry_buckets__[b] = -1;
    for (int i = 0; i < RAMFS_MAX_DENTRIES; i++)
    {
        ramfs_dentries__[i].is_used_ = false;
        ramfs_dentries__[i].name_[0] = '\0';
        ramfs_dentries__[i].parent_ino_ = -1;
        ramfs_dentries__[i].ino_idx_ = -1;
        ramfs_dentries__[i].hash_next_ = (i + 1 < RAMFS_MAX_DENTRIES) ? (i32)(i + 1) : -1;
        ramfs_dentries__[i].sib_next_ = -1;
    }
    ramfs_dentry_free__ = 0;
    ramfs_inodes__[0].is_used_ = true;
    ramfs_inodes__[0].is_dir_ = true;
    ramfs_inodes__[0].parent_dir_ino_ = 0;
    ramfs_inodes__[0].mode_ = 01777;
    ramfs_inodes__[0].nlink_ = 2;
    ramfs_total_bytes__ = 0;
    is_ramfs_init__ = true;
}
void ramfs__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ramfs_lock__, &flags);
    ramfs__init__();
    spin_unlock_irqrestore(&ramfs_lock__, flags);
}
static int ramfs__find_child_dentry__(int parent_ino, const char *name)
{
    if (!ramfs_dentries__ || !name)
        return -1;
    u32 b = ramfs_hash_dentry(parent_ino, name);
    i32 idx = ramfs_dentry_buckets__[b];
    while (idx >= 0)
    {
        if (ramfs_dentries__[idx].is_used_ && ramfs_dentries__[idx].parent_ino_ == parent_ino && strcmp(ramfs_dentries__[idx].name_, name) == 0)
            return (int)idx;
        idx = ramfs_dentries__[idx].hash_next_;
    }
    return -1;
}
static void ramfs__dentry_link__(int den)
{
    struct ramfs_dentry *d = &ramfs_dentries__[den];
    u32 b = ramfs_hash_dentry(d->parent_ino_, d->name_);
    d->hash_next_ = ramfs_dentry_buckets__[b];
    ramfs_dentry_buckets__[b] = (i32)den;
    if (d->parent_ino_ >= 0 && d->parent_ino_ < RAMFS_MAX_NODES)
    {
        d->sib_next_ = ramfs_inodes__[d->parent_ino_].child_head_;
        ramfs_inodes__[d->parent_ino_].child_head_ = (i32)den;
        ramfs_inodes__[d->parent_ino_].mtime_ = vfs__fetch_unix_time();
    }
}
static void ramfs__dentry_unlink__(int den)
{
    struct ramfs_dentry *d = &ramfs_dentries__[den];
    u32 b = ramfs_hash_dentry(d->parent_ino_, d->name_);
    i32 *pp = &ramfs_dentry_buckets__[b];
    while (*pp >= 0)
    {
        if (*pp == (i32)den)
        {
            *pp = d->hash_next_;
            break;
        }
        pp = &ramfs_dentries__[*pp].hash_next_;
    }
    if (d->parent_ino_ >= 0 && d->parent_ino_ < RAMFS_MAX_NODES)
    {
        i32 *sp = &ramfs_inodes__[d->parent_ino_].child_head_;
        while (*sp >= 0)
        {
            if (*sp == (i32)den)
            {
                *sp = d->sib_next_;
                break;
            }
            sp = &ramfs_dentries__[*sp].sib_next_;
        }
        ramfs_inodes__[d->parent_ino_].mtime_ = vfs__fetch_unix_time();
    }
    d->hash_next_ = -1;
    d->sib_next_ = -1;
}
static void ramfs__free_dentry__(int den)
{
    if (!ramfs_dentries__ || den < 0 || den >= RAMFS_MAX_DENTRIES || !ramfs_dentries__[den].is_used_)
        return;
    ramfs__dentry_unlink__(den);
    ramfs_dentries__[den].is_used_ = false;
    ramfs_dentries__[den].name_[0] = '\0';
    ramfs_dentries__[den].parent_ino_ = -1;
    ramfs_dentries__[den].ino_idx_ = -1;
    ramfs_dentries__[den].hash_next_ = ramfs_dentry_free__;
    ramfs_dentry_free__ = (i32)den;
}
static int ramfs__alloc_dentry__(int parent_ino, const char *name, int ino_idx)
{
    if (!ramfs_dentries__ || ramfs_dentry_free__ < 0)
        return -1;
    i32 den = ramfs_dentry_free__;
    ramfs_dentry_free__ = ramfs_dentries__[den].hash_next_;
    ramfs_dentries__[den].is_used_ = true;
    strncpy(ramfs_dentries__[den].name_, name, 255);
    ramfs_dentries__[den].name_[255] = '\0';
    ramfs_dentries__[den].parent_ino_ = parent_ino;
    ramfs_dentries__[den].ino_idx_ = ino_idx;
    ramfs__dentry_link__((int)den);
    return (int)den;
}
static int ramfs__alloc_inode__(int parent_dir_ino, bool is_dir, bool is_symlink, u32 mode)
{
    if (!ramfs_inodes__)
        return -1;
    for (int i = 1; i < RAMFS_MAX_NODES; i++)
    {
        if (!ramfs_inodes__[i].is_used_)
        {
            memset(&ramfs_inodes__[i], 0, sizeof(ramfs_inodes__[i]));
            ramfs_inodes__[i].is_used_ = true;
            ramfs_inodes__[i].is_dir_ = is_dir;
            ramfs_inodes__[i].is_symlink_ = is_symlink;
            ramfs_inodes__[i].parent_dir_ino_ = is_dir ? parent_dir_ino : -1;
            ramfs_inodes__[i].child_head_ = -1;
            ramfs_inodes__[i].mode_ = mode;
            ramfs_inodes__[i].uid_ = cur_task ? (u32)cur_task->euid_ : 0;
            ramfs_inodes__[i].gid_ = cur_task ? (u32)cur_task->egid_ : 0;
            ramfs_inodes__[i].mtime_ = vfs__fetch_unix_time();
            ramfs_inodes__[i].nlink_ = is_dir ? 2U : 1U;
            return i;
        }
    }
    return -1;
}
static int ramfs__alloc_entry__(int parent_ino, const char *name, bool is_dir, bool is_symlink, u32 mode, int *out_dentry)
{
    int ino = ramfs__alloc_inode__(parent_ino, is_dir, is_symlink, mode);
    if (ino < 0)
        return -1;
    int den = ramfs__alloc_dentry__(parent_ino, name, ino);
    if (den < 0)
    {
        ramfs__free_inode_storage__(ino);
        return -1;
    }
    if (is_dir && parent_ino >= 0 && parent_ino < RAMFS_MAX_NODES && ramfs_inodes__[parent_ino].is_used_)
        ramfs_inodes__[parent_ino].nlink_++;
    if (out_dentry)
        *out_dentry = den;
    return ino;
}
static const char *strip_mount_prefix(const char *path, const char *mp)
{
    if (!path || path[0] != '/')
        return path;
    if (mp && mp[0] && strcmp(mp, "/") != 0)
    {
        usize mlen = strlen(mp);
        bool match = true;
        for (usize i = 0; i < mlen; i++)
        {
            char a = path[i];
            char b = mp[i];
            if (a >= 'A' && a <= 'Z')
                a += 32;
            if (b >= 'A' && b <= 'Z')
                b += 32;
            if (a != b)
            {
                match = false;
                break;
            }
        }
        if (match && (path[mlen] == '\0' || path[mlen] == '/'))
            return path[mlen] ? (path + mlen) : "/";
    }
    return path;
}
static int ramfs__resolve_path_ex__(struct vfs_mount *mount, const char *path, int *out_ino, int *out_dentry, int *out_parent_ino, char *out_leaf, bool follow_last)
{
    if (!ramfs_path_scratch__)
        return -err_nomem;
    char *cur_buf = ramfs_path_scratch__;
    char *target = ramfs_path_scratch__ + VFS_PATH_MAX;
    char *combined = ramfs_path_scratch__ + (VFS_PATH_MAX * 2);
    const char *mp = mount ? mount->mount_point_ : "/tmp";
    const char *norm_in = strip_mount_prefix(path, mp);
    if (!norm_in || norm_in[0] == '\0' || (norm_in[0] == '/' && norm_in[1] == '\0'))
    {
        if (out_ino)
            *out_ino = 0;
        if (out_dentry)
            *out_dentry = -1;
        if (out_parent_ino)
            *out_parent_ino = 0;
        if (out_leaf)
            out_leaf[0] = '\0';
        return 0;
    }
    strncpy(cur_buf, norm_in, (usize)(VFS_PATH_MAX - 1));
    cur_buf[VFS_PATH_MAX - 1] = '\0';
    int cur_ino = 0;
    for (int depth = 0; depth <= RAMFS_MAX_SYMLINK_DEPTH; depth++)
    {
        const char *p = cur_buf;
        if (*p == '/')
            cur_ino = 0;
        while (*p == '/')
            p++;
        if (*p == '\0')
        {
            if (out_ino)
                *out_ino = cur_ino;
            if (out_dentry)
                *out_dentry = -1;
            if (out_parent_ino)
                *out_parent_ino = ramfs_inodes__[cur_ino].is_dir_ ? ramfs_inodes__[cur_ino].parent_dir_ino_ : 0;
            if (out_leaf)
                out_leaf[0] = '\0';
            return 0;
        }
        bool restarted = false;
        while (*p)
        {
            if (!ramfs_inodes__[cur_ino].is_dir_)
                return -err_notdir;
            if (ramfs__check_dir_exec__(cur_ino) != 0)
                return -err_acces;
            char token[256];
            int tlen = 0;
            while (*p && *p != '/' && tlen < 255)
                token[tlen++] = *p++;
            if (*p && *p != '/')
                return -err_nametoolong;
            token[tlen] = '\0';
            while (*p == '/')
                p++;
            bool is_last = (*p == '\0');
            if (strcmp(token, ".") == 0)
            {
                if (is_last)
                {
                    if (out_ino)
                        *out_ino = cur_ino;
                    if (out_dentry)
                        *out_dentry = -1;
                    if (out_parent_ino)
                        *out_parent_ino = ramfs_inodes__[cur_ino].parent_dir_ino_;
                    if (out_leaf)
                        out_leaf[0] = '\0';
                    return 0;
                }
                continue;
            }
            if (strcmp(token, "..") == 0)
            {
                if (ramfs_inodes__[cur_ino].is_dir_ && ramfs_inodes__[cur_ino].parent_dir_ino_ >= 0)
                    cur_ino = ramfs_inodes__[cur_ino].parent_dir_ino_;
                if (is_last)
                {
                    if (out_ino)
                        *out_ino = cur_ino;
                    if (out_dentry)
                        *out_dentry = -1;
                    if (out_parent_ino)
                        *out_parent_ino = ramfs_inodes__[cur_ino].parent_dir_ino_;
                    if (out_leaf)
                        out_leaf[0] = '\0';
                    return 0;
                }
                continue;
            }
            int den = ramfs__find_child_dentry__(cur_ino, token);
            int child = (den >= 0) ? ramfs_dentries__[den].ino_idx_ : -1;
            if (child >= 0 && ramfs_inodes__[child].is_symlink_ && (!is_last || follow_last))
            {
                if (depth >= RAMFS_MAX_SYMLINK_DEPTH)
                    return -err_loop;
                if (!ramfs_inodes__[child].data_ || ramfs_inodes__[child].size_ == 0)
                    return -err_noent;
                u32 tsz = ramfs_inodes__[child].size_;
                if (tsz >= (u32)VFS_PATH_MAX)
                    tsz = (u32)(VFS_PATH_MAX - 1);
                memcpy(target, ramfs_inodes__[child].data_, tsz);
                target[tsz] = '\0';
                const char *stripped = strip_mount_prefix(target, mp);
                if (!is_last)
                {
                    usize sl = strlen(stripped);
                    usize rl = strlen(p);
                    if (sl + 1 + rl >= (usize)VFS_PATH_MAX)
                        return -err_nametoolong;
                    strcpy(combined, stripped);
                    strcat(combined, "/");
                    strcat(combined, p);
                }
                else
                {
                    strncpy(combined, stripped, (usize)(VFS_PATH_MAX - 1));
                    combined[VFS_PATH_MAX - 1] = '\0';
                }
                strncpy(cur_buf, combined, (usize)(VFS_PATH_MAX - 1));
                cur_buf[VFS_PATH_MAX - 1] = '\0';
                if (cur_buf[0] == '/')
                    cur_ino = 0;
                restarted = true;
                break;
            }
            if (is_last)
            {
                if (out_leaf)
                    strcpy(out_leaf, token);
                if (out_parent_ino)
                    *out_parent_ino = cur_ino;
                if (out_dentry)
                    *out_dentry = den;
                if (out_ino)
                    *out_ino = child;
                return (child >= 0) ? 0 : -err_noent;
            }
            if (child < 0)
                return -err_noent;
            if (!ramfs_inodes__[child].is_dir_)
                return -err_notdir;
            cur_ino = child;
        }
        if (!restarted)
            break;
    }
    return -err_loop;
}
static int ramfs__node_read(struct vfs_node *node, u64 off, u32 sz, u8 *out_buf)
{
    if (!node || !node->ptr_ || !out_buf || sz == 0)
        return 0;
    struct ramfs_inode *e = (struct ramfs_inode *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&ramfs_lock__, &flags);
    if (!e->is_used_ || off >= e->size_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return 0;
    }
    u32 avail = e->size_ - (u32)off;
    u32 to_read = (sz < avail) ? sz : avail;
    u32 done = 0;
    u32 cur_off = (u32)off;
    while (done < to_read)
    {
        u32 pg_idx = cur_off / PAGE_SIZE;
        u32 pg_off = cur_off % PAGE_SIZE;
        u32 chunk = PAGE_SIZE - pg_off;
        if (chunk > to_read - done)
            chunk = to_read - done;
        u8 *pg = ramfs__fetch_page__(e, pg_idx, false, 0);
        if (pg)
            memcpy(out_buf + done, pg + pg_off, chunk);
        else
            memset(out_buf + done, 0, chunk);
        done += chunk;
        cur_off += chunk;
    }
    spin_unlock_irqrestore(&ramfs_lock__, flags);
    return (int)done;
}
static bool is_ramfs_write_blocked(u32 fl, bool is_append_write)
{
    if (fl & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_READONLY))
        return true;
    if ((fl & TRIESTA_FL_APPEND) && !is_append_write)
        return true;
    return false;
}
static int ramfs__node_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    struct ramfs_inode *e = (struct ramfs_inode *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&ramfs_lock__, &flags);
    if (!e->is_used_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_perm;
    }
    if (is_ramfs_write_blocked(e->flags_, (node->flags_ & O_APPEND) != 0))
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_perm;
    }
    if (node->flags_ & O_APPEND)
    {
        off = e->size_;
        node->position_ = e->size_;
    }
    if (off > RAMFS_MAX_BYTES || sz > RAMFS_MAX_BYTES - off)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_nospc;
    }
    u32 done = 0;
    u32 cur_off = (u32)off;
    int err = 0;
    while (done < sz)
    {
        u32 pg_idx = cur_off / PAGE_SIZE;
        u32 pg_off = cur_off % PAGE_SIZE;
        u32 chunk = PAGE_SIZE - pg_off;
        if (chunk > sz - done)
            chunk = sz - done;
        u8 *pg = ramfs__fetch_page__(e, pg_idx, true, &err);
        if (!pg)
            break;
        memcpy(pg + pg_off, buf + done, chunk);
        done += chunk;
        cur_off += chunk;
    }
    if (done > 0)
    {
        if (off + done > e->size_)
            e->size_ = (u32)(off + done);
        if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
            e->mode_ &= ~06000U;
        node->size_ = e->size_;
    }
    spin_unlock_irqrestore(&ramfs_lock__, flags);
    return (done > 0) ? (int)done : err;
}
static void ramfs__node_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct ramfs_inode *e = (struct ramfs_inode *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&ramfs_lock__, &flags);
    if (e->open_refs_ > 0)
        e->open_refs_--;
    if (e->nlink_ == 0 && e->open_refs_ <= 0 && e->is_used_)
    {
        int idx = (int)(e - ramfs_inodes__);
        ramfs__free_inode_storage__(idx);
    }
    spin_unlock_irqrestore(&ramfs_lock__, flags);
}
static int ramfs__node_fchmod(struct vfs_node *node, u32 mode)
{
    if (!node || !node->ptr_)
        return -err_badf;
    struct ramfs_inode *e = (struct ramfs_inode *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&ramfs_lock__, &flags);
    if (!e->is_used_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_badf;
    }
    if (e->flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        (u32)cur_task->euid_ != e->uid_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        mode &= ~06000U;
    e->mode_ = mode & 07777U;
    e->mtime_ = vfs__fetch_unix_time();
    node->mode_ = (node->mode_ & ~07777U) | (e->mode_ & 07777U);
    node->mtime_ = e->mtime_;
    spin_unlock_irqrestore(&ramfs_lock__, flags);
    return 0;
}
static int ramfs__node_fchown(struct vfs_node *node, u32 uid, u32 gid)
{
    if (!node || !node->ptr_)
        return -err_badf;
    struct ramfs_inode *e = (struct ramfs_inode *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&ramfs_lock__, &flags);
    if (!e->is_used_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_badf;
    }
    if (e->flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_perm;
    }
    if (uid != (u32)-1)
        e->uid_ = uid;
    if (gid != (u32)-1)
        e->gid_ = gid;
    e->mode_ &= ~06000U;
    e->mtime_ = vfs__fetch_unix_time();
    node->uid_ = e->uid_;
    node->gid_ = e->gid_;
    node->mode_ = (node->mode_ & ~07777U) | (e->mode_ & 07777U);
    node->mtime_ = e->mtime_;
    spin_unlock_irqrestore(&ramfs_lock__, flags);
    return 0;
}
static int ramfs__node_truncate(struct vfs_node *node, u64 new_sz_64)
{
    if (!node || !node->ptr_)
        return -err_badf;
    if (new_sz_64 > 0x7FFFFFFFULL)
        return -err_inval;
    u32 new_sz = (u32)new_sz_64;
    struct ramfs_inode *e = (struct ramfs_inode *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&ramfs_lock__, &flags);
    if (!e->is_used_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_badf;
    }
    if (e->is_dir_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_isdir;
    }
    if (is_ramfs_write_blocked(e->flags_, false))
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_perm;
    }
    if (new_sz == 0)
    {
        ramfs__free_file_pages__(e);
        e->size_ = 0;
    }
    else if (new_sz <= e->size_)
    {
        u32 keep_pages = (new_sz + PAGE_SIZE - 1U) / PAGE_SIZE;
        u32 tail_off = new_sz % PAGE_SIZE;
        if (tail_off != 0)
        {
            u8 *pg = ramfs__fetch_page__(e, new_sz / PAGE_SIZE, false, 0);
            if (pg)
                memset(pg + tail_off, 0, PAGE_SIZE - tail_off);
        }
        if (e->chunks_)
        {
            u32 max_p = (u32)e->chunk_cap_ * RAMFS_CHUNK_PAGES;
            for (u32 p = keep_pages; p < max_p; p++)
            {
                u32 c = p / RAMFS_CHUNK_PAGES;
                u32 k = p % RAMFS_CHUNK_PAGES;
                if (e->chunks_[c] && e->chunks_[c][k])
                {
                    pmm__mfree_page(e->chunks_[c][k]);
                    e->chunks_[c][k] = 0;
                    if (ramfs_total_bytes__ >= PAGE_SIZE)
                        ramfs_total_bytes__ -= PAGE_SIZE;
                    if (e->cap_ >= PAGE_SIZE)
                        e->cap_ -= PAGE_SIZE;
                }
            }
        }
        e->size_ = new_sz;
    }
    else
    {
        if ((u64)new_sz > RAMFS_MAX_BYTES)
        {
            spin_unlock_irqrestore(&ramfs_lock__, flags);
            return -err_nospc;
        }
        e->size_ = new_sz;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        e->mode_ &= ~06000U;
    node->size_ = e->size_;
    spin_unlock_irqrestore(&ramfs_lock__, flags);
    return 0;
}
static int ramfs__node_stat(struct vfs_node *node, struct stat *out_st)
{
    if (!node || !node->ptr_ || !out_st)
        return -err_badf;
    irq_flags_t flags;
    spin_lock_irqsave(&ramfs_lock__, &flags);
    struct ramfs_inode *e = (struct ramfs_inode *)node->ptr_;
    if (!e->is_used_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, flags);
        return -err_badf;
    }
    u32 ftype = e->is_symlink_ ? 0120000U : (e->is_dir_ ? 0040000U : 0100000U);
    out_st->size_ = e->size_;
    out_st->is_dir_ = e->is_dir_ ? 1 : 0;
    out_st->mode_ = ftype | (e->mode_ & 07777U);
    out_st->uid_ = e->uid_;
    out_st->gid_ = e->gid_;
    out_st->mtime_ = e->mtime_;
    out_st->st_ino_ = node->inode_;
    out_st->st_nlink_ = e->nlink_;
    spin_unlock_irqrestore(&ramfs_lock__, flags);
    return 0;
}
static bool is_ramfs_fatal_lookup_err(int err)
{
    return err == -err_notdir || err == -err_loop || err == -err_acces;
}
static int ramfs__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    ramfs__init();
    mount->fs_data_ = (void *)1;
    return 0;
}
static int ramfs__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    if (!path || !out_node)
        return -err_inval;
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    bool follow_last = ((flags & O_NOFOLLOW) == 0) && ((flags & (O_CREAT | O_EXCL)) != (O_CREAT | O_EXCL));
    int idx = -1;
    int parent_idx = -1;
    char leaf[256] = {0};
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, &parent_idx, leaf, follow_last);
    if (is_ramfs_fatal_lookup_err(rres))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return rres;
    }
    bool is_found = (rres == 0 && idx >= 0);
    if (is_found && ramfs_inodes__[idx].is_symlink_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        if ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL))
            return -err_exist;
        return -err_loop;
    }
    if (!is_found)
    {
        if (!(flags & O_CREAT))
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_noent;
        }
        if (parent_idx < 0 || leaf[0] == '\0')
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_noent;
        }
        if (ramfs__check_perm__(parent_idx, O_WRONLY) != 0)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_acces;
        }
        if (is_ramfs_write_blocked(ramfs_inodes__[parent_idx].flags_, true))
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_perm;
        }
        u32 um = (cur_task && cur_task->is_ring3_) ? (u32)(cur_task->umask_ & 0777U) : 022U;
        u32 create_mode = (flags & 0x20000000U) ? (u32)((flags >> 20) & 0777U) : (0666U & ~um);
        idx = ramfs__alloc_entry__(parent_idx, leaf, false, false, create_mode, 0);
        if (idx < 0)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_nospc;
        }
    }
    else
    {
        if ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL))
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_exist;
        }
        if (ramfs_inodes__[idx].is_dir_ && (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_CREAT)))
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_isdir;
        }
        if (ramfs__check_perm__(idx, flags) != 0)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_acces;
        }
        if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND))
        {
            bool is_app = ((flags & O_APPEND) != 0) && !(flags & O_TRUNC);
            if (is_ramfs_write_blocked(ramfs_inodes__[idx].flags_, is_app))
            {
                spin_unlock_irqrestore(&ramfs_lock__, irq_f);
                return -err_perm;
            }
        }
        if (flags & O_TRUNC)
        {
            if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
                ramfs_inodes__[idx].mode_ &= ~06000U;
            ramfs_inodes__[idx].mtime_ = vfs__fetch_unix_time();
            ramfs__free_file_pages__(&ramfs_inodes__[idx]);
            ramfs_inodes__[idx].size_ = 0;
        }
    }
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_nomem;
    }
    memset(node, 0, sizeof(struct vfs_node));
    strncpy(node->name_, leaf[0] ? leaf : "/", 255);
    node->size_ = ramfs_inodes__[idx].size_;
    node->inode_ = (u32)(idx + 1);
    node->mode_ = (ramfs_inodes__[idx].is_dir_ ? 0040000U : 0100000U) | (ramfs_inodes__[idx].mode_ & 07777U);
    node->uid_ = ramfs_inodes__[idx].uid_;
    node->gid_ = ramfs_inodes__[idx].gid_;
    node->mtime_ = ramfs_inodes__[idx].mtime_;
    node->flags_ = (u32)flags;
    node->refcount_ = 1;
    node->read_ = ramfs__node_read;
    node->write_ = ramfs__node_write;
    node->close_ = ramfs__node_close;
    node->truncate_ = ramfs__node_truncate;
    node->fchmod_ = ramfs__node_fchmod;
    node->fchown_ = ramfs__node_fchown;
    node->stat_ = ramfs__node_stat;
    node->ptr_ = &ramfs_inodes__[idx];
    ramfs_inodes__[idx].open_refs_++;
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    *out_node = node;
    return 0;
}
static int ramfs__readdir_off(struct vfs_mount *mount, const char *path, u64 offset, struct vfs_dirent *entries, int max_entries)
{
    if (!entries || max_entries <= 0)
        return -err_inval;
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int dir_idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &dir_idx, 0, 0, 0, true);
    if (rres != 0 || dir_idx < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return (rres == -err_notdir || rres == -err_loop || rres == -err_acces) ? rres : -err_noent;
    }
    if (!ramfs_inodes__[dir_idx].is_dir_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_notdir;
    }
    if (ramfs__check_perm__(dir_idx, O_RDONLY) != 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_acces;
    }
    int count = 0;
    u64 seen = 0;
    if (count < max_entries)
    {
        if (seen >= offset)
        {
            strcpy(entries[count].name_, ".");
            entries[count].is_dir_ = true;
            entries[count].size_ = 0;
            count++;
        }
        seen++;
    }
    if (count < max_entries)
    {
        if (seen >= offset)
        {
            strcpy(entries[count].name_, "..");
            entries[count].is_dir_ = true;
            entries[count].size_ = 0;
            count++;
        }
        seen++;
    }
    for (i32 i = ramfs_inodes__[dir_idx].child_head_; i >= 0 && count < max_entries; i = ramfs_dentries__[i].sib_next_)
    {
        if (ramfs_dentries__[i].is_used_)
        {
            int ino = ramfs_dentries__[i].ino_idx_;
            if (ino >= 0 && ino < RAMFS_MAX_NODES && ramfs_inodes__[ino].is_used_)
            {
                if (seen < offset)
                {
                    seen++;
                    continue;
                }
                seen++;
                strncpy(entries[count].name_, ramfs_dentries__[i].name_, 255);
                entries[count].name_[255] = '\0';
                entries[count].is_dir_ = ramfs_inodes__[ino].is_dir_;
                entries[count].size_ = ramfs_inodes__[ino].size_;
                count++;
            }
        }
    }
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return count;
}
static int ramfs__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    return ramfs__readdir_off(mount, path, 0, entries, max_entries);
}
static int ramfs__mkdir_mode(struct vfs_mount *mount, const char *path, u32 mode)
{
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int parent_idx = -1;
    char leaf[256] = {0};
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, &parent_idx, leaf, false);
    if (is_ramfs_fatal_lookup_err(rres))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return rres;
    }
    if (rres == 0 && idx >= 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_exist;
    }
    if (parent_idx < 0 || leaf[0] == '\0')
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_noent;
    }
    if (ramfs__check_perm__(parent_idx, O_WRONLY) != 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_acces;
    }
    if (is_ramfs_write_blocked(ramfs_inodes__[parent_idx].flags_, true))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    u32 um = (cur_task && cur_task->is_ring3_) ? (u32)(cur_task->umask_ & 0777U) : 022U;
    u32 dir_mode = ((mode & 0777U) & ~um) & 0777U;
    int new_idx = ramfs__alloc_entry__(parent_idx, leaf, true, false, dir_mode, 0);
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return (new_idx >= 0) ? 0 : -err_nospc;
}
static int ramfs__mkdir(struct vfs_mount *mount, const char *path)
{
    return ramfs__mkdir_mode(mount, path, 0777U);
}
static int ramfs__unlink(struct vfs_mount *mount, const char *path)
{
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int den = -1;
    int parent_idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, &den, &parent_idx, 0, false);
    if (rres != 0 || idx <= 0 || den < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    if (parent_idx >= 0)
    {
        if (ramfs__check_perm__(parent_idx, O_WRONLY) != 0 ||
            ramfs__check_sticky__(parent_idx, idx) != 0)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_acces;
        }
        if (ramfs_inodes__[parent_idx].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_perm;
        }
    }
    if (ramfs_inodes__[idx].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_READONLY))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (ramfs_inodes__[idx].is_dir_ && ramfs_inodes__[idx].child_head_ >= 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_notempty;
    }
    ramfs__free_dentry__(den);
    if (ramfs_inodes__[idx].is_dir_)
    {
        ramfs_inodes__[idx].nlink_ = 0;
        if (parent_idx >= 0 && ramfs_inodes__[parent_idx].nlink_ > 2U)
            ramfs_inodes__[parent_idx].nlink_--;
    }
    else if (ramfs_inodes__[idx].nlink_ > 0)
        ramfs_inodes__[idx].nlink_--;
    if (ramfs_inodes__[idx].nlink_ == 0 && ramfs_inodes__[idx].open_refs_ <= 0)
        ramfs__free_inode_storage__(idx);
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__rename(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int old_idx = -1;
    int old_den = -1;
    int old_parent = -1;
    int ores = ramfs__resolve_path_ex__(mount, old_path, &old_idx, &old_den, &old_parent, 0, false);
    if (ores != 0 || old_idx <= 0 || old_den < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(ores) ? ores : -err_noent;
    }
    int new_idx = -1;
    int new_den = -1;
    int new_parent = -1;
    char leaf[256] = {0};
    int nres = ramfs__resolve_path_ex__(mount, new_path, &new_idx, &new_den, &new_parent, leaf, false);
    if (is_ramfs_fatal_lookup_err(nres))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return nres;
    }
    if (new_idx == old_idx)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return 0;
    }
    if (new_idx == 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_busy;
    }
    if (new_parent < 0 || leaf[0] == '\0')
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_noent;
    }
    if (new_idx > 0)
    {
        if (ramfs_inodes__[old_idx].is_dir_ && !ramfs_inodes__[new_idx].is_dir_)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_notdir;
        }
        if (!ramfs_inodes__[old_idx].is_dir_ && ramfs_inodes__[new_idx].is_dir_)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_isdir;
        }
        if (ramfs_inodes__[new_idx].is_dir_ && ramfs_inodes__[new_idx].child_head_ >= 0)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_notempty;
        }
        if (ramfs__check_sticky__(new_parent, new_idx) != 0)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_acces;
        }
        if (ramfs_inodes__[new_idx].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_READONLY))
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_perm;
        }
    }
    if (old_parent >= 0)
    {
        if (ramfs__check_perm__(old_parent, O_WRONLY) != 0 ||
            ramfs__check_sticky__(old_parent, old_idx) != 0)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_acces;
        }
        if (ramfs_inodes__[old_parent].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_perm;
        }
    }
    if (ramfs_inodes__[old_idx].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_READONLY))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (ramfs__check_perm__(new_parent, O_WRONLY) != 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_acces;
    }
    if (ramfs_inodes__[new_parent].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (ramfs_inodes__[old_idx].is_dir_)
    {
        int walk = new_parent;
        while (walk > 0)
        {
            if (walk == old_idx)
            {
                spin_unlock_irqrestore(&ramfs_lock__, irq_f);
                return -err_inval;
            }
            walk = ramfs_inodes__[walk].parent_dir_ino_;
        }
        ramfs_inodes__[old_idx].parent_dir_ino_ = new_parent;
        if (old_parent != new_parent)
        {
            if (old_parent >= 0 && ramfs_inodes__[old_parent].nlink_ > 2U)
                ramfs_inodes__[old_parent].nlink_--;
            if (new_parent >= 0)
                ramfs_inodes__[new_parent].nlink_++;
        }
    }
    if (new_idx > 0 && new_den >= 0)
    {
        ramfs__free_dentry__(new_den);
        if (ramfs_inodes__[new_idx].is_dir_)
        {
            ramfs_inodes__[new_idx].nlink_ = 0;
            if (new_parent >= 0 && ramfs_inodes__[new_parent].nlink_ > 2U)
                ramfs_inodes__[new_parent].nlink_--;
        }
        else if (ramfs_inodes__[new_idx].nlink_ > 0)
            ramfs_inodes__[new_idx].nlink_--;
        if (ramfs_inodes__[new_idx].nlink_ == 0 && ramfs_inodes__[new_idx].open_refs_ <= 0)
            ramfs__free_inode_storage__(new_idx);
    }
    ramfs__dentry_unlink__(old_den);
    strncpy(ramfs_dentries__[old_den].name_, leaf, 255);
    ramfs_dentries__[old_den].name_[255] = '\0';
    ramfs_dentries__[old_den].parent_ino_ = new_parent;
    ramfs__dentry_link__(old_den);
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs_fill_stat(struct vfs_mount *mount, const char *path, struct stat *out_st, bool follow_last)
{
    if (!out_st)
        return -err_inval;
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, 0, 0, follow_last);
    if (rres != 0 || idx < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    u32 ftype = ramfs_inodes__[idx].is_symlink_ ? 0120000U : (ramfs_inodes__[idx].is_dir_ ? 0040000U : 0100000U);
    out_st->size_ = ramfs_inodes__[idx].size_;
    out_st->is_dir_ = ramfs_inodes__[idx].is_dir_ ? 1 : 0;
    out_st->mode_ = ftype | (ramfs_inodes__[idx].mode_ & 07777U);
    out_st->uid_ = ramfs_inodes__[idx].uid_;
    out_st->gid_ = ramfs_inodes__[idx].gid_;
    out_st->mtime_ = ramfs_inodes__[idx].mtime_;
    out_st->st_ino_ = (u32)(idx + 1);
    out_st->st_nlink_ = ramfs_inodes__[idx].nlink_;
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    return ramfs_fill_stat(mount, path, out_st, true);
}
static int ramfs__lstat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    return ramfs_fill_stat(mount, path, out_st, false);
}
static int ramfs__link(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int target_ino = -1;
    int rres = ramfs__resolve_path_ex__(mount, old_path, &target_ino, 0, 0, 0, false);
    if (rres != 0 || target_ino <= 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    if (ramfs_inodes__[target_ino].is_dir_ ||
        (ramfs_inodes__[target_ino].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND)))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    int new_ino = -1;
    int new_parent = -1;
    char leaf[256] = {0};
    int nres = ramfs__resolve_path_ex__(mount, new_path, &new_ino, 0, &new_parent, leaf, false);
    if (is_ramfs_fatal_lookup_err(nres))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return nres;
    }
    if (new_ino >= 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_exist;
    }
    if (new_parent < 0 || leaf[0] == '\0')
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_noent;
    }
    if (ramfs__check_perm__(new_parent, O_WRONLY) != 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_acces;
    }
    if (is_ramfs_write_blocked(ramfs_inodes__[new_parent].flags_, true))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (ramfs__alloc_dentry__(new_parent, leaf, target_ino) < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_nospc;
    }
    ramfs_inodes__[target_ino].nlink_++;
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__symlink(struct vfs_mount *mount, const char *target, const char *link_path)
{
    if (!target || target[0] == '\0')
        return -err_noent;
    usize tlen = strlen(target);
    if (tlen > 255)
        return -err_nametoolong;
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int parent_idx = -1;
    char leaf[256] = {0};
    int rres = ramfs__resolve_path_ex__(mount, link_path, &idx, 0, &parent_idx, leaf, false);
    if (is_ramfs_fatal_lookup_err(rres))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return rres;
    }
    if (rres == 0 && idx >= 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_exist;
    }
    if (parent_idx < 0 || leaf[0] == '\0')
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_noent;
    }
    if (ramfs__check_perm__(parent_idx, O_WRONLY) != 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_acces;
    }
    if (is_ramfs_write_blocked(ramfs_inodes__[parent_idx].flags_, true))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (ramfs_total_bytes__ + tlen + 1 > RAMFS_MAX_BYTES)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_nospc;
    }
    u8 *buf = (u8 *)malloc_kern(tlen + 1);
    if (!buf)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_nomem;
    }
    memcpy(buf, target, tlen + 1);
    int ino = ramfs__alloc_entry__(parent_idx, leaf, false, true, 0777U, 0);
    if (ino < 0)
    {
        mfree_kern(buf);
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_nospc;
    }
    ramfs_inodes__[ino].data_ = buf;
    ramfs_inodes__[ino].size_ = (u32)tlen;
    ramfs_inodes__[ino].cap_ = (u32)(tlen + 1);
    ramfs_total_bytes__ += (u64)(tlen + 1);
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__readlink(struct vfs_mount *mount, const char *path, char *out_buf, int max_len)
{
    if (!out_buf || max_len <= 0)
        return -err_inval;
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, 0, 0, false);
    if (rres != 0 || idx < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    if (!ramfs_inodes__[idx].is_symlink_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_inval;
    }
    u32 to_copy = ramfs_inodes__[idx].size_;
    if (to_copy > (u32)max_len)
        to_copy = (u32)max_len;
    if (to_copy > 0 && ramfs_inodes__[idx].data_)
        memcpy(out_buf, ramfs_inodes__[idx].data_, to_copy);
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return (int)to_copy;
}
static int ramfs__chmod(struct vfs_mount *mount, const char *path, u32 mode)
{
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, 0, 0, true);
    if (rres != 0 || idx < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        (u32)cur_task->euid_ != ramfs_inodes__[idx].uid_)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (ramfs_inodes__[idx].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    u32 clean_mode = mode & 07777U;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        clean_mode &= ~06000U;
    ramfs_inodes__[idx].mode_ = clean_mode;
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__chown(struct vfs_mount *mount, const char *path, u32 uid, u32 gid)
{
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, 0, 0, true);
    if (rres != 0 || idx < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    if (ramfs_inodes__[idx].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (uid != (u32)-1)
        ramfs_inodes__[idx].uid_ = uid;
    if (gid != (u32)-1)
        ramfs_inodes__[idx].gid_ = gid;
    ramfs_inodes__[idx].mode_ &= ~06000U;
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__get_flags(struct vfs_mount *mount, const char *path, u32 *out_flags)
{
    if (!out_flags)
        return -err_inval;
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, 0, 0, false);
    if (rres != 0 || idx < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    *out_flags = ramfs_inodes__[idx].flags_;
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__set_flags(struct vfs_mount *mount, const char *path, u32 new_flags)
{
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, 0, 0, true);
    if (rres != 0 || idx < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        if ((u32)cur_task->euid_ != ramfs_inodes__[idx].uid_)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_perm;
        }
        u32 root_only = TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND;
        if (((ramfs_inodes__[idx].flags_ ^ new_flags) & root_only) != 0)
        {
            spin_unlock_irqrestore(&ramfs_lock__, irq_f);
            return -err_perm;
        }
    }
    u32 allowed = TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_NODUMP | TRIESTA_FL_HIDDEN | TRIESTA_FL_SYSTEM | TRIESTA_FL_READONLY;
    ramfs_inodes__[idx].flags_ = (ramfs_inodes__[idx].flags_ & ~allowed) | (new_flags & allowed);
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__utime(struct vfs_mount *mount, const char *path, u32 atime, u32 mtime, bool is_follow)
{
    (void)atime;
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    int idx = -1;
    int rres = ramfs__resolve_path_ex__(mount, path, &idx, 0, 0, 0, is_follow);
    if (rres != 0 || idx < 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return is_ramfs_fatal_lookup_err(rres) ? rres : -err_noent;
    }
    if (ramfs_inodes__[idx].flags_ & (TRIESTA_FL_IMMUTABLE | TRIESTA_FL_APPEND | TRIESTA_FL_READONLY))
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_perm;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
        (u32)cur_task->euid_ != ramfs_inodes__[idx].uid_ &&
        ramfs__check_perm__(idx, O_WRONLY) != 0)
    {
        spin_unlock_irqrestore(&ramfs_lock__, irq_f);
        return -err_acces;
    }
    ramfs_inodes__[idx].mtime_ = mtime ? mtime : vfs__fetch_unix_time();
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    return 0;
}
static int ramfs__statvfs(struct vfs_mount *mount, u64 *out_bsize, u64 *out_blocks, u64 *out_bfree, u64 *out_bavail, u64 *out_files, u64 *out_ffree)
{
    (void)mount;
    irq_flags_t irq_f;
    spin_lock_irqsave(&ramfs_lock__, &irq_f);
    ramfs__init__();
    u64 total_blks = RAMFS_MAX_BYTES / PAGE_SIZE;
    u64 used_blks = (ramfs_total_bytes__ + PAGE_SIZE - 1U) / PAGE_SIZE;
    u64 free_blks = (total_blks > used_blks) ? (total_blks - used_blks) : 0;
    u64 free_inodes = 0;
    if (ramfs_inodes__)
    {
        for (int i = 0; i < RAMFS_MAX_NODES; i++)
        {
            if (!ramfs_inodes__[i].is_used_)
                free_inodes++;
        }
    }
    spin_unlock_irqrestore(&ramfs_lock__, irq_f);
    if (out_bsize)
        *out_bsize = PAGE_SIZE;
    if (out_blocks)
        *out_blocks = total_blks;
    if (out_bfree)
        *out_bfree = free_blks;
    if (out_bavail)
        *out_bavail = free_blks;
    if (out_files)
        *out_files = RAMFS_MAX_NODES;
    if (out_ffree)
        *out_ffree = free_inodes;
    return 0;
}
struct vfs_fs_ops ramfs_fs_ops__ =
    {
        .name_ = "ramfs",
        .mount_ = ramfs__mount,
        .open_node_ = ramfs__open_node,
        .readdir_ = ramfs__readdir,
        .readdir_off_ = ramfs__readdir_off,
        .mkdir_ = ramfs__mkdir,
        .mkdir_mode_ = ramfs__mkdir_mode,
        .unlink_ = ramfs__unlink,
        .rename_ = ramfs__rename,
        .stat_ = ramfs__stat,
        .chmod_ = ramfs__chmod,
        .chown_ = ramfs__chown,
        .get_flags_ = ramfs__get_flags,
        .set_flags_ = ramfs__set_flags,
        .utime_ = ramfs__utime,
        .link_ = ramfs__link,
        .symlink_ = ramfs__symlink,
        .readlink_ = ramfs__readlink,
        .lstat_ = ramfs__lstat,
        .statvfs_ = ramfs__statvfs};

// end