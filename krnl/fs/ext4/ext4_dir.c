// ext4_dir.c
// last updated: 27/12/2026
#include "ext4_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "fs/path_handler.h"
#include "mm/heap.h"
static bool is_ext4_in_group(u32 gid, const struct task *task)
{
    if (task->egid_ == (int)gid)
        return true;
    int ng = task->ngroups_;
    if (ng > TASK_MAX_GROUPS)
        ng = TASK_MAX_GROUPS;
    for (int i = 0; i < ng; i++)
    {
        if (task->groups_[i] == gid)
            return true;
    }
    return false;
}
bool is_ext4_perm_ok(const struct ext4_inode *in, u32 mask)
{
    if (!cur_task || !cur_task->is_ring3_)
        return true;
    if (cur_task->euid_ == 0)
    {
        if (mask & 1U)
            return (in->i_mode_ & 0111U) != 0 || (in->i_mode_ & EXT4_S_IFMT) == EXT4_S_IFDIR;
        return true;
    }
    u32 perms = 0;
    if (cur_task->euid_ == (int)ext4__inode_uid(in))
        perms = (in->i_mode_ >> 6) & 7U;
    else if (is_ext4_in_group(ext4__inode_gid(in), cur_task))
        perms = (in->i_mode_ >> 3) & 7U;
    else
        perms = in->i_mode_ & 7U;
    return (perms & mask) == mask;
}
bool is_ext4_write_blocked(u32 flags, bool is_append)
{
    if (flags & EXT4_FL_IMMUTABLE)
        return true;
    if ((flags & EXT4_FL_APPEND) && !is_append)
        return true;
    return false;
}
static inline u32 dir_usable_sz(const struct ext4_fs_info *fs)
{
    if (fs->has_csum_ && fs->blk_sz_ >= 24U)
        return fs->blk_sz_ - (u32)sizeof(struct ext4_dir_entry_tail);
    return fs->blk_sz_;
}
static inline u16 dir_entry_min_len(u8 name_len)
{
    return (u16)(((u32)name_len + 8U + 3U) & ~3U);
}
static bool is_dir_blk_valid(const struct ext4_fs_info *fs, u32 dir_ino, const struct ext4_inode *dir_in, const u8 *blk)
{
    if (!fs->has_csum_ || (dir_in->i_flags_ & EXT4_FL_INDEX))
        return true;
    return is_ext4_dir_blk_csum_ok(fs, dir_ino, dir_in->i_generation_, blk);
}
u32 ext4__dir_lookup(struct ext4_fs_info *fs, u32 dir_ino, const struct ext4_inode *dir_in, const char *name, u8 *out_ft)
{
    if (!fs || !dir_in || !name || !name[0])
        return 0;
    usize nlen = strlen(name);
    if (nlen > 255U)
        return 0;
    u32 num_blks = ext4__dir_num_blks(fs, dir_in);
    u8 *blk = fs->dir_scratch_;
    bool is_owned = false;
    if (!blk)
    {
        blk = (u8 *)malloc_kern(fs->blk_sz_);
        if (!blk)
            return 0;
        is_owned = true;
    }
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0 || !is_dir_blk_valid(fs, dir_ino, dir_in, blk))
            continue;
        u32 off = 0;
        while (off + 8U <= fs->blk_sz_)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (de->inode_ != 0 && de->name_len_ == nlen && (u32)de->name_len_ + 8U <= (u32)de->rec_len_ &&
                memcmp(de->name_, name, nlen) == 0)
            {
                u32 found = de->inode_;
                if (out_ft)
                    *out_ft = de->file_type_;
                if (is_owned)
                    mfree_kern(blk);
                return found;
            }
            off += de->rec_len_;
        }
    }
    if (is_owned)
        mfree_kern(blk);
    return 0;
}
int ext4__init_dir_block(struct ext4_fs_info *fs, u32 dir_ino, u32 dir_gen, u32 parent_ino, u8 *blk)
{
    memset(blk, 0, fs->blk_sz_);
    u32 usable = dir_usable_sz(fs);
    struct ext4_dir_entry *dot = (struct ext4_dir_entry *)blk;
    dot->inode_ = dir_ino;
    dot->rec_len_ = 12U;
    dot->name_len_ = 1U;
    dot->file_type_ = EXT4_FT_DIR;
    dot->name_[0] = '.';
    struct ext4_dir_entry *dotdot = (struct ext4_dir_entry *)(blk + 12U);
    dotdot->inode_ = parent_ino;
    dotdot->rec_len_ = (u16)(usable - 12U);
    dotdot->name_len_ = 2U;
    dotdot->file_type_ = EXT4_FT_DIR;
    dotdot->name_[0] = '.';
    dotdot->name_[1] = '.';
    if (fs->has_csum_)
        ext4__dir_blk_csum_set(fs, dir_ino, dir_gen, blk);
    return 0;
}
int ext4__dir_add_entry(struct ext4_fs_info *fs, u32 dir_ino, struct ext4_inode *dir_in, const char *name, u32 child_ino, u8 file_type)
{
    if (!fs || !dir_in || !name || !name[0])
        return -err_inval;
    usize nlen = strlen(name);
    if (nlen > 255U)
        return -err_nametoolong;
    if (fs->has_csum_ && (dir_in->i_flags_ & EXT4_FL_INDEX))
        return -err_opnotsupp;
    u16 need = dir_entry_min_len((u8)nlen);
    u32 usable = dir_usable_sz(fs);
    u8 *blk = (u8 *)malloc_kern(fs->blk_sz_);
    if (!blk)
        return -err_nomem;
    bool cleared_idx = false;
    if (dir_in->i_flags_ & EXT4_FL_INDEX)
    {
        dir_in->i_flags_ &= ~EXT4_FL_INDEX;
        cleared_idx = true;
    }
    u32 num_blks = ext4__dir_num_blks(fs, dir_in);
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0)
            continue;
        if (!cleared_idx && !is_dir_blk_valid(fs, dir_ino, dir_in, blk))
            continue;
        u32 off = 0;
        while (off + 8U <= usable)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (fs->has_csum_ && off == usable && de->inode_ == 0 && de->file_type_ == EXT4_FT_DIR_CSUM)
                break;
            u32 eff_rec = de->rec_len_;
            if (off + eff_rec > usable)
                eff_rec = usable - off;
            if (de->inode_ == 0 && eff_rec >= need)
            {
                de->inode_ = child_ino;
                de->name_len_ = (u8)nlen;
                de->file_type_ = file_type;
                de->rec_len_ = (u16)eff_rec;
                memcpy(de->name_, name, nlen);
                if (fs->has_csum_)
                    ext4__dir_blk_csum_set(fs, dir_ino, dir_in->i_generation_, blk);
                int wrc = ext4__write_blk(fs, pblk, blk);
                mfree_kern(blk);
                if (wrc != 0)
                    return -err_io;
                dir_in->i_mtime_ = vfs__fetch_unix_time();
                dir_in->i_ctime_ = dir_in->i_mtime_;
                return ext4__write_inode(fs, dir_ino, dir_in);
            }
            if (de->inode_ != 0)
            {
                u16 actual = dir_entry_min_len(de->name_len_);
                if (eff_rec >= (u32)actual + (u32)need)
                {
                    u16 rem = (u16)(eff_rec - actual);
                    de->rec_len_ = actual;
                    struct ext4_dir_entry *ne = (struct ext4_dir_entry *)(blk + off + actual);
                    ne->inode_ = child_ino;
                    ne->rec_len_ = rem;
                    ne->name_len_ = (u8)nlen;
                    ne->file_type_ = file_type;
                    memcpy(ne->name_, name, nlen);
                    if (fs->has_csum_)
                        ext4__dir_blk_csum_set(fs, dir_ino, dir_in->i_generation_, blk);
                    int wrc = ext4__write_blk(fs, pblk, blk);
                    mfree_kern(blk);
                    if (wrc != 0)
                        return -err_io;
                    dir_in->i_mtime_ = vfs__fetch_unix_time();
                    dir_in->i_ctime_ = dir_in->i_mtime_;
                    return ext4__write_inode(fs, dir_ino, dir_in);
                }
            }
            off += de->rec_len_;
        }
    }
    if (num_blks >= 4096U)
    {
        mfree_kern(blk);
        return -err_nospc;
    }
    u64 new_pblk = 0;
    int mrc = ext4__map_blk_alloc(fs, dir_ino, dir_in, num_blks, &new_pblk);
    if (mrc != 0 || new_pblk == 0)
    {
        if (cleared_idx)
            ext4__write_inode(fs, dir_ino, dir_in);
        mfree_kern(blk);
        return mrc ? mrc : -err_nospc;
    }
    memset(blk, 0, fs->blk_sz_);
    struct ext4_dir_entry *ne = (struct ext4_dir_entry *)blk;
    ne->inode_ = child_ino;
    ne->rec_len_ = (u16)usable;
    ne->name_len_ = (u8)nlen;
    ne->file_type_ = file_type;
    memcpy(ne->name_, name, nlen);
    if (fs->has_csum_)
        ext4__dir_blk_csum_set(fs, dir_ino, dir_in->i_generation_, blk);
    int wrc = ext4__write_blk(fs, new_pblk, blk);
    mfree_kern(blk);
    if (wrc != 0)
        return -err_io;
    ext4__inode_set_size(dir_in, (u64)(num_blks + 1U) * (u64)fs->blk_sz_);
    dir_in->i_mtime_ = vfs__fetch_unix_time();
    dir_in->i_ctime_ = dir_in->i_mtime_;
    return ext4__write_inode(fs, dir_ino, dir_in);
}
int ext4__dir_rm_entry(struct ext4_fs_info *fs, u32 dir_ino, struct ext4_inode *dir_in, const char *name)
{
    if (!fs || !dir_in || !name || !name[0])
        return -err_inval;
    usize nlen = strlen(name);
    if (nlen > 255U)
        return -err_nametoolong;
    if (fs->has_csum_ && (dir_in->i_flags_ & EXT4_FL_INDEX))
        return -err_opnotsupp;
    u8 *blk = (u8 *)malloc_kern(fs->blk_sz_);
    if (!blk)
        return -err_nomem;
    u32 num_blks = ext4__dir_num_blks(fs, dir_in);
    u32 usable = dir_usable_sz(fs);
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0 || !is_dir_blk_valid(fs, dir_ino, dir_in, blk))
            continue;
        u32 off = 0;
        struct ext4_dir_entry *prev = 0;
        while (off + 8U <= usable)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (de->inode_ != 0 && de->name_len_ == nlen && (u32)de->name_len_ + 8U <= (u32)de->rec_len_ &&
                memcmp(de->name_, name, nlen) == 0)
            {
                if (prev && (u32)prev->rec_len_ + (u32)de->rec_len_ <= usable)
                    prev->rec_len_ = (u16)(prev->rec_len_ + de->rec_len_);
                else
                    de->inode_ = 0;
                if (dir_in->i_flags_ & EXT4_FL_INDEX)
                    dir_in->i_flags_ &= ~EXT4_FL_INDEX;
                if (fs->has_csum_)
                    ext4__dir_blk_csum_set(fs, dir_ino, dir_in->i_generation_, blk);
                int wrc = ext4__write_blk(fs, pblk, blk);
                mfree_kern(blk);
                if (wrc != 0)
                    return -err_io;
                dir_in->i_mtime_ = vfs__fetch_unix_time();
                dir_in->i_ctime_ = dir_in->i_mtime_;
                return ext4__write_inode(fs, dir_ino, dir_in);
            }
            prev = de;
            off += de->rec_len_;
        }
    }
    mfree_kern(blk);
    return -err_noent;
}
int ext4__dir_replace_entry(struct ext4_fs_info *fs, u32 dir_ino, struct ext4_inode *dir_in, const char *name, u32 new_ino, u8 new_ft)
{
    if (!fs || !dir_in || !name || !name[0])
        return -err_inval;
    usize nlen = strlen(name);
    if (nlen > 255U)
        return -err_nametoolong;
    if (fs->has_csum_ && (dir_in->i_flags_ & EXT4_FL_INDEX))
        return -err_opnotsupp;
    u8 *blk = (u8 *)malloc_kern(fs->blk_sz_);
    if (!blk)
        return -err_nomem;
    u32 num_blks = ext4__dir_num_blks(fs, dir_in);
    u32 usable = dir_usable_sz(fs);
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0 || !is_dir_blk_valid(fs, dir_ino, dir_in, blk))
            continue;
        u32 off = 0;
        while (off + 8U <= usable)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (de->inode_ != 0 && de->name_len_ == nlen && (u32)de->name_len_ + 8U <= (u32)de->rec_len_ &&
                memcmp(de->name_, name, nlen) == 0)
            {
                de->inode_ = new_ino;
                de->file_type_ = new_ft;
                if (fs->has_csum_)
                    ext4__dir_blk_csum_set(fs, dir_ino, dir_in->i_generation_, blk);
                int wrc = ext4__write_blk(fs, pblk, blk);
                mfree_kern(blk);
                if (wrc != 0)
                    return -err_io;
                dir_in->i_mtime_ = vfs__fetch_unix_time();
                dir_in->i_ctime_ = dir_in->i_mtime_;
                return ext4__write_inode(fs, dir_ino, dir_in);
            }
            off += de->rec_len_;
        }
    }
    mfree_kern(blk);
    return -err_noent;
}
bool is_ext4_dir_empty(struct ext4_fs_info *fs, u32 dir_ino, const struct ext4_inode *dir_in)
{
    u8 *blk = (u8 *)malloc_kern(fs->blk_sz_);
    if (!blk)
        return false;
    u32 num_blks = ext4__dir_num_blks(fs, dir_in);
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0 || !is_dir_blk_valid(fs, dir_ino, dir_in, blk))
        {
            mfree_kern(blk);
            return false;
        }
        u32 off = 0;
        while (off + 8U <= fs->blk_sz_)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (de->inode_ != 0 && (u32)de->name_len_ + 8U <= (u32)de->rec_len_)
            {
                bool is_dot = (de->name_len_ == 1 && de->name_[0] == '.');
                bool is_dotdot = (de->name_len_ == 2 && de->name_[0] == '.' && de->name_[1] == '.');
                if (!is_dot && !is_dotdot)
                {
                    mfree_kern(blk);
                    return false;
                }
            }
            off += de->rec_len_;
        }
    }
    mfree_kern(blk);
    return true;
}
int ext4__readlink_inode(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, char *out_buf, int max_len)
{
    if (!fs || !in || !out_buf || max_len <= 0)
        return -err_inval;
    if ((in->i_mode_ & EXT4_S_IFMT) != EXT4_S_IFLNK)
        return -err_inval;
    u64 sz = ext4__inode_size(in);
    int copy_len = ((u64)max_len < sz) ? max_len : (int)sz;
    if (is_ext4_fast_symlink(in))
    {
        memcpy(out_buf, (const u8 *)in->i_block_, (usize)copy_len);
        if (copy_len < max_len)
            out_buf[copy_len] = '\0';
        return copy_len;
    }
    int r = ext4__inode_read_data(fs, ino, in, 0, (u32)copy_len, (u8 *)out_buf);
    if (r < 0)
        return r;
    if (r < max_len)
        out_buf[r] = '\0';
    return r;
}
struct ext4_path_work
{
    char cur_path_[VFS_PATH_MAX];
    char resolved_prefix_[VFS_PATH_MAX];
    char comp_[256];
    char target_[VFS_PATH_MAX];
    char rebuilt_[VFS_PATH_MAX * 2];
    char norm_[VFS_PATH_MAX];
};
int ext4__resolve_path(struct ext4_fs_info *fs, const char *path, bool follow_last, u32 *out_ino, struct ext4_inode *out_in, u32 *out_parent_ino, char *out_last_comp)
{
    if (!fs || !path)
        return -err_inval;
    bool is_req_pub = (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0);
    if (path[0] == '/' && path[1] != '\0')
    {
        u32 c_ino = 0;
        u32 c_pino = EXT4_ROOT_INO;
        struct ext4_inode c_in;
        int cr = ext4__pcache_lookup(fs, path, is_req_pub, &c_ino, &c_pino, &c_in);
        if (cr == 0)
        {
            bool is_sym = (c_in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFLNK;
            if (!is_sym || !follow_last)
            {
                if (out_ino)
                    *out_ino = c_ino;
                if (out_in)
                    *out_in = c_in;
                if (out_parent_ino)
                    *out_parent_ino = c_pino;
                if (out_last_comp)
                {
                    const char *slash = path;
                    for (const char *q = path; *q; q++)
                    {
                        if (*q == '/')
                            slash = q + 1;
                    }
                    strncpy(out_last_comp, slash, 255);
                    out_last_comp[255] = '\0';
                }
                return 0;
            }
        }
        else if (cr == 1 && !out_parent_ino && !out_last_comp)
        {
            return -err_noent;
        }
    }
    struct ext4_path_work *wk = (struct ext4_path_work *)malloc_kern_raw(sizeof(*wk));
    if (!wk)
        return -err_nomem;
    strncpy(wk->cur_path_, path, sizeof(wk->cur_path_) - 1);
    wk->cur_path_[sizeof(wk->cur_path_) - 1] = '\0';
    int rc = 0;
    for (int depth = 0; depth <= EXT4_MAX_SYMLINK_DEPTH; depth++)
    {
        u32 cur_ino = EXT4_ROOT_INO;
        u32 last_pino = EXT4_ROOT_INO;
        bool is_pub_walk = true;
        struct ext4_inode cur_in;
        if (ext4__read_inode(fs, cur_ino, &cur_in) != 0)
        {
            rc = -err_io;
            break;
        }
        if (out_parent_ino)
            *out_parent_ino = EXT4_ROOT_INO;
        if (out_last_comp)
            out_last_comp[0] = '\0';
        const char *p = wk->cur_path_;
        while (*p == '/')
            p++;
        if (*p == '\0')
        {
            if (out_ino)
                *out_ino = cur_ino;
            if (out_in)
                *out_in = cur_in;
            rc = 0;
            break;
        }
        wk->resolved_prefix_[0] = '\0';
        bool is_restarting = false;
        while (*p)
        {
            if ((cur_in.i_mode_ & EXT4_S_IFMT) != EXT4_S_IFDIR)
            {
                rc = -err_notdir;
                goto done;
            }
            if ((cur_in.i_mode_ & 0111U) != 0111U)
                is_pub_walk = false;
            if (!is_ext4_perm_ok(&cur_in, 1U))
            {
                rc = -err_acces;
                goto done;
            }
            int clen = 0;
            while (*p && *p != '/')
            {
                if (clen >= 255)
                {
                    rc = -err_nametoolong;
                    goto done;
                }
                wk->comp_[clen++] = *p++;
            }
            wk->comp_[clen] = '\0';
            while (*p == '/')
                p++;
            bool is_last = (*p == '\0');
            if (is_last)
            {
                last_pino = cur_ino;
                if (out_parent_ino)
                    *out_parent_ino = cur_ino;
                if (out_last_comp)
                    strcpy(out_last_comp, wk->comp_);
            }
            u32 next_ino = ext4__dir_lookup(fs, cur_ino, &cur_in, wk->comp_, 0);
            if (next_ino == 0)
            {
                if (depth == 0 && is_last)
                    ext4__pcache_insert_neg(fs, path, is_pub_walk);
                rc = -err_noent;
                goto done;
            }
            struct ext4_inode next_in;
            if (ext4__read_inode(fs, next_ino, &next_in) != 0)
            {
                rc = -err_io;
                goto done;
            }
            if ((next_in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFLNK && (!is_last || follow_last))
            {
                if (depth >= EXT4_MAX_SYMLINK_DEPTH)
                {
                    rc = -err_loop;
                    goto done;
                }
                int tlen = ext4__readlink_inode(fs, next_ino, &next_in, wk->target_, (int)sizeof(wk->target_));
                if (tlen < 0)
                {
                    rc = tlen;
                    goto done;
                }
                if (wk->target_[0] == '/')
                {
                    strncpy(wk->rebuilt_, wk->target_, sizeof(wk->rebuilt_) - 1);
                    wk->rebuilt_[sizeof(wk->rebuilt_) - 1] = '\0';
                }
                else
                {
                    wk->rebuilt_[0] = '\0';
                    if (wk->resolved_prefix_[0])
                    {
                        strncpy(wk->rebuilt_, wk->resolved_prefix_, sizeof(wk->rebuilt_) - 1);
                        wk->rebuilt_[sizeof(wk->rebuilt_) - 1] = '\0';
                    }
                    usize rlen = strlen(wk->rebuilt_);
                    if (rlen + 1 + (usize)tlen >= sizeof(wk->rebuilt_))
                    {
                        rc = -err_nametoolong;
                        goto done;
                    }
                    strcat(wk->rebuilt_, "/");
                    strcat(wk->rebuilt_, wk->target_);
                }
                if (!is_last)
                {
                    usize rlen = strlen(wk->rebuilt_);
                    usize plen = strlen(p);
                    if (rlen + 1 + plen >= sizeof(wk->rebuilt_))
                    {
                        rc = -err_nametoolong;
                        goto done;
                    }
                    strcat(wk->rebuilt_, "/");
                    strcat(wk->rebuilt_, p);
                }
                if (path__norm_full(wk->rebuilt_, "/", wk->norm_, (int)sizeof(wk->norm_)) != 0)
                {
                    rc = -err_nametoolong;
                    goto done;
                }
                strcpy(wk->cur_path_, wk->norm_);
                is_restarting = true;
                break;
            }
            usize plen = strlen(wk->resolved_prefix_);
            if (plen + 1 + (usize)clen < sizeof(wk->resolved_prefix_))
            {
                strcat(wk->resolved_prefix_, "/");
                strcat(wk->resolved_prefix_, wk->comp_);
            }
            cur_ino = next_ino;
            cur_in = next_in;
        }
        if (!is_restarting)
        {
            if (depth == 0)
                ext4__pcache_insert(fs, path, cur_ino, last_pino, &cur_in, is_pub_walk);
            if (out_ino)
                *out_ino = cur_ino;
            if (out_in)
                *out_in = cur_in;
            rc = 0;
            break;
        }
    }
done:
    mfree_kern(wk);
    return rc;
}

// end
