// ext2_dir.c
// last updated: 17/11/2026
#include "ext2_internal.h"
#include "posix/errno.h"
#include "custody.h"
#include "dlib/string.h"
#include "mm/heap.h"
int ext2__check_perm(const struct ext2_inode *inode, int flags, struct task *task)
{
    if (!task || !task->is_ring3_ || task->euid_ == 0)
        return 0;
    u16 mode = inode->i_mode_;
    u16 req = 0;
    if ((flags & 3) == O_RDONLY || (flags & 3) == O_RDWR)
        req |= 04;
    if ((flags & 3) == O_WRONLY || (flags & 3) == O_RDWR || (flags & (O_CREAT | O_TRUNC | O_APPEND)))
        req |= 02;
    if ((u16)task->euid_ == inode->i_uid_)
        return (((mode >> 6) & req) == req) ? 0 : -err_acces;
    if ((u16)task->gid_ == inode->i_gid_)
        return (((mode >> 3) & req) == req) ? 0 : -err_acces;
    return ((mode & req) == req) ? 0 : -err_acces;
}
int ext2__grp_dir(struct ext2_fs_info *fs, struct ext2_inode *dir_inode, const char *name, u32 *out_ino, u8 *out_type)
{
    u32 dir_sz = dir_inode->i_size_;
    u32 off = 0;
    usize target_len = strlen(name);
    u8 *block_buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!block_buf)
        return -err_nomem;
    while (off < dir_sz)
    {
        u32 block_idx = off / fs->blk_sz_;
        u32 phys_blk = ext2__fetch_blk_lba(fs, dir_inode, block_idx);
        if (phys_blk == 0)
        {
            off += fs->blk_sz_;
            continue;
        }
        if (ext2__read_blk(fs, phys_blk, block_buf) != 0)
        {
            mfree_kern(block_buf);
            return -err_io;
        }
        u32 in_block_off = 0;
        while (in_block_off < fs->blk_sz_ && (off + in_block_off) < dir_sz)
        {
            struct ext2_dir_entry_2 *entry = (struct ext2_dir_entry_2 *)(block_buf + in_block_off);
            if (entry->rec_len_ == 0)
                break;
            if (entry->inode_ != 0 && entry->name_len_ == target_len)
            {
                bool is_match = (strncmp(entry->name_, name, target_len) == 0);
                if (!is_match)
                {
                    is_match = true;
                    for (usize k = 0; k < target_len; k++)
                    {
                        char c1 = entry->name_[k];
                        char c2 = name[k];
                        if (c1 >= 'A' && c1 <= 'Z')
                            c1 += 32;
                        if (c2 >= 'A' && c2 <= 'Z')
                            c2 += 32;
                        if (c1 != c2)
                        {
                            is_match = false;
                            break;
                        }
                    }
                }
                if (is_match)
                {
                    if (out_ino)
                        *out_ino = entry->inode_;
                    if (out_type)
                        *out_type = entry->file_type_;
                    mfree_kern(block_buf);
                    return 0;
                }
            }
            in_block_off += entry->rec_len_;
        }
        off += fs->blk_sz_;
    }
    mfree_kern(block_buf);
    return -err_noent;
}
int ext2__resolve_path(struct ext2_fs_info *fs, const char *path, u32 *out_ino, struct ext2_inode *out_inode)
{
    if (path && custody__grp(path, out_ino, out_inode) == 0)
    {
        if (out_ino && out_inode)
        {
            struct ext2_incore_inode *ic = ext2__find_incore__(fs, *out_ino);
            if (ic)
                *out_inode = ic->inode_;
        }
        return 0;
    }
    u32 curr_ino = EXT2_ROOT_INO;
    struct ext2_inode curr_inode;
    if (ext2__read_inode(fs, curr_ino, &curr_inode) != 0)
        return -err_io;
    if (!path || path[0] == '\0' || (path[0] == '/' && path[1] == '\0'))
    {
        if (out_ino)
            *out_ino = curr_ino;
        if (out_inode)
        {
            struct ext2_incore_inode *ic = ext2__find_incore__(fs, curr_ino);
            *out_inode = ic ? ic->inode_ : curr_inode;
        }
        return 0;
    }
    const char *p = path;
    char token[256];
    while (*p)
    {
        while (*p == '/')
            p++;
        if (*p == '\0')
            break;
        int tlen = 0;
        while (*p && *p != '/' && tlen < 255)
            token[tlen++] = *p++;
        token[tlen] = '\0';
        if (!(curr_inode.i_mode_ & EXT2_S_IFDIR))
            return -err_notdir;
        u32 next_ino = 0;
        u8 type = 0;
        if (ext2__grp_dir(fs, &curr_inode, token, &next_ino, &type) != 0)
            return -err_noent;
        if (ext2__read_inode(fs, next_ino, &curr_inode) != 0)
            return -err_io;
        curr_ino = next_ino;
    }
    struct ext2_incore_inode *ic = ext2__find_incore__(fs, curr_ino);
    if (ic)
        curr_inode = ic->inode_;
    if (out_ino)
        *out_ino = curr_ino;
    if (out_inode)
        *out_inode = curr_inode;
    if (path)
        custody__insert(path, curr_ino, &curr_inode);
    return 0;
}
int ext2__dir_add_entry(struct ext2_fs_info *fs, u32 dir_ino, struct ext2_inode *dir_inode, const char *name, u32 target_ino, u8 file_type)
{
    usize name_len = strlen(name);
    if (name_len > 255)
        return -err_nametoolong;
    u16 needed_len = (u16)((8 + name_len + 3) & ~3U);
    u8 *block_buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!block_buf)
        return -err_nomem;
    u32 dir_sz = dir_inode->i_size_;
    u32 num_blocks = (dir_sz + fs->blk_sz_ - 1) / fs->blk_sz_;
    for (u32 b = 0; b < num_blocks; b++)
    {
        u32 phys_blk = ext2__fetch_blk_lba(fs, dir_inode, b);
        if (phys_blk == 0)
            continue;
        if (ext2__read_blk(fs, phys_blk, block_buf) != 0)
            continue;
        u32 in_block = 0;
        while (in_block < fs->blk_sz_)
        {
            struct ext2_dir_entry_2 *entry = (struct ext2_dir_entry_2 *)(block_buf + in_block);
            if (entry->rec_len_ == 0)
                break;
            u16 actual_len = (entry->inode_ == 0) ? 0 : (u16)((8 + entry->name_len_ + 3) & ~3U);
            if (entry->inode_ == 0 && entry->rec_len_ >= needed_len)
            {
                if (entry->rec_len_ >= needed_len + 12)
                {
                    u16 rem = entry->rec_len_ - needed_len;
                    entry->rec_len_ = needed_len;
                    struct ext2_dir_entry_2 *hole =
                        (struct ext2_dir_entry_2 *)((char *)entry + needed_len);
                    hole->inode_ = 0;
                    hole->rec_len_ = rem;
                    hole->name_len_ = 0;
                    hole->file_type_ = 0;
                }
                entry->inode_ = target_ino;
                entry->name_len_ = (u8)name_len;
                entry->file_type_ = file_type;
                memcpy(entry->name_, name, name_len);
                ext2__write_blk(fs, phys_blk, block_buf);
                mfree_kern(block_buf);
                return 0;
            }
            if (entry->inode_ != 0 && entry->rec_len_ >= actual_len + needed_len)
            {
                u16 old_rec = entry->rec_len_;
                entry->rec_len_ = actual_len;
                struct ext2_dir_entry_2 *new_entry =
                    (struct ext2_dir_entry_2 *)(block_buf + in_block + actual_len);
                new_entry->inode_ = target_ino;
                new_entry->rec_len_ = old_rec - actual_len;
                new_entry->name_len_ = (u8)name_len;
                new_entry->file_type_ = file_type;
                memcpy(new_entry->name_, name, name_len);
                ext2__write_blk(fs, phys_blk, block_buf);
                mfree_kern(block_buf);
                return 0;
            }
            in_block += entry->rec_len_;
        }
    }
    u32 new_block = ext2__inode_fetch_or_alloc_blk(fs, dir_ino, dir_inode, num_blocks);
    if (new_block == 0)
    {
        mfree_kern(block_buf);
        return -err_nospc;
    }
    memset(block_buf, 0, fs->blk_sz_);
    struct ext2_dir_entry_2 *first_entry = (struct ext2_dir_entry_2 *)block_buf;
    first_entry->inode_ = target_ino;
    first_entry->rec_len_ = (u16)fs->blk_sz_;
    first_entry->name_len_ = (u8)name_len;
    first_entry->file_type_ = file_type;
    memcpy(first_entry->name_, name, name_len);
    ext2__write_blk(fs, new_block, block_buf);
    dir_inode->i_size_ += fs->blk_sz_;
    ext2__write_inode(fs, dir_ino, dir_inode);
    mfree_kern(block_buf);
    return 0;
}
int ext2__dir_rm_entry(struct ext2_fs_info *fs, u32 dir_ino, struct ext2_inode *dir_inode, const char *name)
{
    (void)dir_ino;
    usize target_len = strlen(name);
    u8 *block_buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!block_buf)
        return -err_nomem;
    u32 dir_sz = dir_inode->i_size_;
    u32 num_blocks = (dir_sz + fs->blk_sz_ - 1) / fs->blk_sz_;
    for (u32 b = 0; b < num_blocks; b++)
    {
        u32 phys_blk = ext2__fetch_blk_lba(fs, dir_inode, b);
        if (phys_blk == 0)
            continue;
        if (ext2__read_blk(fs, phys_blk, block_buf) != 0)
            continue;
        u32 in_block = 0;
        struct ext2_dir_entry_2 *prev = 0;
        while (in_block < fs->blk_sz_)
        {
            struct ext2_dir_entry_2 *entry = (struct ext2_dir_entry_2 *)(block_buf + in_block);
            if (entry->rec_len_ == 0)
                break;
            if (entry->inode_ != 0 && entry->name_len_ == target_len &&
                strncmp(entry->name_, name, target_len) == 0)
            {
                if (prev)
                    prev->rec_len_ += entry->rec_len_;
                else
                    entry->inode_ = 0;
                ext2__write_blk(fs, phys_blk, block_buf);
                mfree_kern(block_buf);
                return 0;
            }
            prev = entry;
            in_block += entry->rec_len_;
        }
    }
    mfree_kern(block_buf);
    return -err_noent;
}
void ext2__split_path(const char *path, char *out_parent, char *out_name)
{
    char clean[256];
    strncpy(clean, path, 255);
    clean[255] = '\0';
    int len = strlen(clean);
    while (len > 1 && clean[len - 1] == '/')
        clean[--len] = '\0';
    int last_slash = -1;
    for (int i = len - 1; i >= 0; i--)
    {
        if (clean[i] == '/')
        {
            last_slash = i;
            break;
        }
    }
    if (last_slash == -1)
    {
        strcpy(out_parent, "/");
        strcpy(out_name, clean);
    }
    else if (last_slash == 0)
    {
        strcpy(out_parent, "/");
        strcpy(out_name, clean + 1);
    }
    else
    {
        strncpy(out_parent, clean, last_slash);
        out_parent[last_slash] = '\0';
        strcpy(out_name, clean + last_slash + 1);
    }
}
bool is_ext2_dir_empty(struct ext2_fs_info *fs, struct ext2_inode *dir_inode)
{
    u8 *block_buf = (u8 *)malloc_kern(fs->blk_sz_);
    if (!block_buf)
        return false;
    u32 dir_sz = dir_inode->i_size_;
    u32 num_blocks = (dir_sz + fs->blk_sz_ - 1) / fs->blk_sz_;
    for (u32 b = 0; b < num_blocks; b++)
    {
        u32 phys_blk = ext2__fetch_blk_lba(fs, dir_inode, b);
        if (phys_blk == 0)
            continue;
        if (ext2__read_blk(fs, phys_blk, block_buf) != 0)
            continue;
        u32 in_block = 0;
        while (in_block < fs->blk_sz_)
        {
            struct ext2_dir_entry_2 *entry = (struct ext2_dir_entry_2 *)(block_buf + in_block);
            if (entry->rec_len_ == 0)
                break;
            if (entry->inode_ != 0)
            {
                if (!(entry->name_len_ == 1 && entry->name_[0] == '.') &&
                    !(entry->name_len_ == 2 && entry->name_[0] == '.' && entry->name_[1] == '.'))
                {
                    mfree_kern(block_buf);
                    return false;
                }
            }
            in_block += entry->rec_len_;
        }
    }
    mfree_kern(block_buf);
    return true;
}

// end