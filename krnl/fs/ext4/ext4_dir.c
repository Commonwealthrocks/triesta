// ext4_dir.c
// last updated: 14/12/2026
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
    if (ng > 16)
        ng = 16;
    for (int i = 0; i < ng; i++)
    {
        if (task->groups_[i] == (int)gid)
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
static bool is_name_case_eq(const char *a, const char *b, usize len)
{
    for (usize i = 0; i < len; i++)
    {
        char c1 = a[i];
        char c2 = b[i];
        if (c1 >= 'A' && c1 <= 'Z')
            c1 = (char)(c1 + 32);
        if (c2 >= 'A' && c2 <= 'Z')
            c2 = (char)(c2 + 32);
        if (c1 != c2)
            return false;
    }
    return true;
}
u32 ext4__dir_lookup(struct ext4_fs_info *fs, u32 dir_ino, const struct ext4_inode *dir_in, const char *name, u8 *out_ft)
{
    if (!fs || !dir_in || !name || !name[0])
        return 0;
    usize nlen = strlen(name);
    if (nlen > 255U)
        return 0;
    u64 dir_sz = ext4__inode_size(dir_in);
    u32 num_blks = (u32)((dir_sz + (u64)fs->blk_sz_ - 1ULL) / (u64)fs->blk_sz_);
    u8 *blk = fs->dir_scratch_;
    bool is_owned = false;
    if (!blk)
    {
        blk = (u8 *)malloc_kern(fs->blk_sz_);
        if (!blk)
            return 0;
        is_owned = true;
    }
    u32 ci_ino = 0;
    u8 ci_ft = 0;
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0)
            continue;
        u32 off = 0;
        while (off + 8U <= fs->blk_sz_)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (de->inode_ != 0 && de->name_len_ == nlen && (u32)de->name_len_ + 8U <= (u32)de->rec_len_)
            {
                if (memcmp(de->name_, name, nlen) == 0)
                {
                    u32 found = de->inode_;
                    if (out_ft)
                        *out_ft = de->file_type_;
                    if (is_owned)
                        mfree_kern(blk);
                    return found;
                }
                if (ci_ino == 0 && is_name_case_eq(de->name_, name, nlen))
                {
                    ci_ino = de->inode_;
                    ci_ft = de->file_type_;
                }
            }
            off += de->rec_len_;
        }
    }
    if (is_owned)
        mfree_kern(blk);
    if (ci_ino != 0 && out_ft)
        *out_ft = ci_ft;
    return ci_ino;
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
    u64 dir_sz = ext4__inode_size(dir_in);
    u32 num_blks = (u32)((dir_sz + (u64)fs->blk_sz_ - 1ULL) / (u64)fs->blk_sz_);
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0)
            continue;
        u32 off = 0;
        while (off + 8U <= usable)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            // do not overwrite the 12-byte csum tail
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
    // allocate a new directory block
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
    u8 *blk = (u8 *)malloc_kern(fs->blk_sz_);
    if (!blk)
        return -err_nomem;
    u64 dir_sz = ext4__inode_size(dir_in);
    u32 num_blks = (u32)((dir_sz + (u64)fs->blk_sz_ - 1ULL) / (u64)fs->blk_sz_);
    u32 usable = dir_usable_sz(fs);
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0)
            continue;
        u32 off = 0;
        struct ext4_dir_entry *prev = 0;
        while (off + 8U <= usable)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (de->inode_ != 0 && de->name_len_ == nlen &&
                (u32)de->name_len_ + 8U <= (u32)de->rec_len_ &&
                is_name_case_eq(de->name_, name, nlen))
            {
                if (prev)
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
    u8 *blk = (u8 *)malloc_kern(fs->blk_sz_);
    if (!blk)
        return -err_nomem;
    u64 dir_sz = ext4__inode_size(dir_in);
    u32 num_blks = (u32)((dir_sz + (u64)fs->blk_sz_ - 1ULL) / (u64)fs->blk_sz_);
    u32 usable = dir_usable_sz(fs);
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0)
            continue;
        u32 off = 0;
        while (off + 8U <= usable)
        {
            struct ext4_dir_entry *de = (struct ext4_dir_entry *)(blk + off);
            if (de->rec_len_ < 8U || (de->rec_len_ & 3U) != 0 || off + (u32)de->rec_len_ > fs->blk_sz_)
                break;
            if (de->inode_ != 0 && de->name_len_ == nlen &&
                (u32)de->name_len_ + 8U <= (u32)de->rec_len_ &&
                is_name_case_eq(de->name_, name, nlen))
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
    u64 dir_sz = ext4__inode_size(dir_in);
    u32 num_blks = (u32)((dir_sz + (u64)fs->blk_sz_ - 1ULL) / (u64)fs->blk_sz_);
    for (u32 b = 0; b < num_blks; b++)
    {
        u64 pblk = 0;
        bool is_unw = false;
        if (ext4__map_blk_ro(fs, dir_ino, dir_in, b, &pblk, &is_unw) != 0 || pblk == 0 || is_unw)
            continue;
        if (ext4__read_blk(fs, pblk, blk) != 0)
            continue;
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
    int copy_len = ((u64)(max_len - 1) < sz) ? (max_len - 1) : (int)sz;
    if (sz <= 60ULL && !(in->i_flags_ & EXT4_FL_EXTENTS) && in->i_blocks_lo_ == 0)
    {
        memcpy(out_buf, (const u8 *)in->i_block_, (usize)copy_len);
        out_buf[copy_len] = '\0';
        return copy_len;
    }
    int r = ext4__inode_read_data(fs, ino, in, 0, (u32)copy_len, (u8 *)out_buf);
    if (r < 0)
        return r;
    out_buf[r] = '\0';
    return r;
}
static int resolve_path_depth(struct ext4_fs_info *fs, const char *path, bool follow_last, int depth, u32 *out_ino, struct ext4_inode *out_in, u32 *out_parent_ino, char *out_last_comp)
{
    if (depth > EXT4_MAX_SYMLINK_DEPTH)
        return -err_loop;
    u32 cur_ino = EXT4_ROOT_INO;
    struct ext4_inode cur_in;
    if (ext4__read_inode(fs, cur_ino, &cur_in) != 0)
        return -err_io;
    if (out_parent_ino)
        *out_parent_ino = EXT4_ROOT_INO;
    if (out_last_comp)
        out_last_comp[0] = '\0';
    const char *p = path ? path : "";
    while (*p == '/')
        p++;
    if (*p == '\0')
    {
        if (out_ino)
            *out_ino = cur_ino;
        if (out_in)
            *out_in = cur_in;
        return 0;
    }
    char resolved_prefix[256];
    resolved_prefix[0] = '\0';
    while (*p)
    {
        if ((cur_in.i_mode_ & EXT4_S_IFMT) != EXT4_S_IFDIR)
            return -err_notdir;
        if (!is_ext4_perm_ok(&cur_in, 1U))
            return -err_acces;
        char comp[256];
        int clen = 0;
        while (*p && *p != '/')
        {
            if (clen >= 255)
                return -err_nametoolong;
            comp[clen++] = *p++;
        }
        comp[clen] = '\0';
        while (*p == '/')
            p++;
        bool is_last = (*p == '\0');
        if (is_last)
        {
            if (out_parent_ino)
                *out_parent_ino = cur_ino;
            if (out_last_comp)
                strcpy(out_last_comp, comp);
        }
        u32 next_ino = ext4__dir_lookup(fs, cur_ino, &cur_in, comp, 0);
        if (next_ino == 0)
            return -err_noent;
        struct ext4_inode next_in;
        if (ext4__read_inode(fs, next_ino, &next_in) != 0)
            return -err_io;
        if ((next_in.i_mode_ & EXT4_S_IFMT) == EXT4_S_IFLNK && (!is_last || follow_last))
        {
            char target[256];
            int tlen = ext4__readlink_inode(fs, next_ino, &next_in, target, (int)sizeof(target));
            if (tlen < 0)
                return tlen;
            char rebuilt[512];
            if (target[0] == '/')
            {
                strncpy(rebuilt, target, sizeof(rebuilt) - 1);
                rebuilt[sizeof(rebuilt) - 1] = '\0';
            }
            else
            {
                rebuilt[0] = '\0';
                if (resolved_prefix[0])
                {
                    strncpy(rebuilt, resolved_prefix, sizeof(rebuilt) - 1);
                    rebuilt[sizeof(rebuilt) - 1] = '\0';
                }
                usize rlen = strlen(rebuilt);
                if (rlen + 1 + (usize)tlen >= sizeof(rebuilt))
                    return -err_nametoolong;
                strcat(rebuilt, "/");
                strcat(rebuilt, target);
            }
            if (!is_last)
            {
                usize rlen = strlen(rebuilt);
                usize plen = strlen(p);
                if (rlen + 1 + plen >= sizeof(rebuilt))
                    return -err_nametoolong;
                strcat(rebuilt, "/");
                strcat(rebuilt, p);
            }
            char norm[256];
            if (path__norm_full(rebuilt, "/", norm, (int)sizeof(norm)) != 0)
                return -err_nametoolong;
            return resolve_path_depth(fs, norm, follow_last, depth + 1, out_ino, out_in, out_parent_ino, out_last_comp);
        }
        usize plen = strlen(resolved_prefix);
        if (plen + 1 + (usize)clen < sizeof(resolved_prefix))
        {
            strcat(resolved_prefix, "/");
            strcat(resolved_prefix, comp);
        }
        cur_ino = next_ino;
        cur_in = next_in;
    }
    if (out_ino)
        *out_ino = cur_ino;
    if (out_in)
        *out_in = cur_in;
    return 0;
}
int ext4__resolve_path(struct ext4_fs_info *fs, const char *path, bool follow_last, u32 *out_ino, struct ext4_inode *out_in, u32 *out_parent_ino, char *out_last_comp)
{
    return resolve_path_depth(fs, path, follow_last, 0, out_ino, out_in, out_parent_ino, out_last_comp);
}

// end