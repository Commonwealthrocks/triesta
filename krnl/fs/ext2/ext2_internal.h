// ext2_internal.h
// last updated: 21/12/2026
#pragma once
#include "fs/ext2.h"
#include "core/task.h"
#include "core/lock.h"
#define EXT2_INCORE_MAX 512
#define EXT2_MAX_SYMLINK_DEPTH 8
struct ext2_incore_inode
{
    struct ext2_fs_info *fs_;
    u32 ino_;
    struct ext2_inode inode_;
    int refcount_;
    bool is_dirty_;
    bool is_unlinked_;
    bool is_used_;
    i16 hash_next_;
};
struct ext2_file_handle
{
    struct ext2_fs_info *fs_;
    u32 ino_;
    struct ext2_incore_inode *ic_;
    char path_[256];
};
extern smp_spinlock_t ext2_lock__;
extern smp_spinlock_t ext2_icache_lock__;
extern struct ext2_incore_inode ext2_icache__[EXT2_INCORE_MAX];
u32 ext2__fetch_unix_time(void);
int ext2__check_perm(const struct ext2_inode *inode, int flags, struct task *task);
struct ext2_incore_inode *ext2__find_incore__(struct ext2_fs_info *fs, u32 ino);
struct ext2_incore_inode *ext2__iget__(struct ext2_fs_info *fs, u32 ino, const struct ext2_inode *init_inode);
void ext2__icache_drop_locked__(struct ext2_incore_inode *ic);
int ext2__read_blk(struct ext2_fs_info *fs, u32 blk_num, u8 *out_buf);
int ext2__write_blk(struct ext2_fs_info *fs, u32 blk_num, const u8 *buf);
int ext2__read_inode(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *out_inode);
int ext2__write_inode(struct ext2_fs_info *fs, u32 ino, const struct ext2_inode *in_inode);
u32 ext2__fetch_blk_lba(struct ext2_fs_info *fs, struct ext2_inode *inode, u32 blk_idx);
void ext2__flush_meta_locked(struct ext2_fs_info *fs);
u32 ext2__alloc_blk_ex(struct ext2_fs_info *fs, bool should_zero);
u32 ext2__alloc_blk(struct ext2_fs_info *fs);
void ext2__free_blk(struct ext2_fs_info *fs, u32 blk_num);
u32 ext2__alloc_inode(struct ext2_fs_info *fs, bool is_dir);
void ext2__free_inode(struct ext2_fs_info *fs, u32 ino, bool is_dir);
void ext2__inode_trunc(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode);
void ext2__inode_trunc_to(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode, u32 new_sz);
u32 ext2__inode_fetch_or_alloc_blk_ex(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode, u32 blk_idx, bool should_zero_data, bool should_write_inode);
u32 ext2__inode_fetch_or_alloc_blk(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode, u32 blk_idx);
int ext2__inode_read_data(struct ext2_fs_info *fs, struct ext2_inode *inode, u64 off, u32 count, u8 *out_buf);
int ext2__inode_write_data(struct ext2_fs_info *fs, u32 ino, struct ext2_inode *inode, u64 off, u32 count, const u8 *buf);
int ext2__grp_dir(struct ext2_fs_info *fs, struct ext2_inode *dir_inode, const char *name, u32 *out_ino, u8 *out_type);
bool is_ext2_custody_ancestors_ok(struct ext2_fs_info *fs, const char *path);
int ext2__resolve_path(struct ext2_fs_info *fs, const char *path, u32 *out_ino, struct ext2_inode *out_inode);
int ext2__resolve_path_ex(struct ext2_fs_info *fs, const char *path, bool follow_last, int depth, u32 *out_ino, struct ext2_inode *out_inode, char *out_resolved, int resolved_cap);
int ext2__read_symlink_target(struct ext2_fs_info *fs, struct ext2_inode *inode, char *out_buf, int buf_cap);
int ext2__dir_add_entry(struct ext2_fs_info *fs, u32 dir_ino, struct ext2_inode *dir_inode, const char *name, u32 target_ino, u8 file_type);
int ext2__dir_replace_entry(struct ext2_fs_info *fs, struct ext2_inode *dir_inode, const char *name, u32 target_ino, u8 file_type);
int ext2__dir_rm_entry(struct ext2_fs_info *fs, u32 dir_ino, struct ext2_inode *dir_inode, const char *name);
void ext2__split_path(const char *path, char *out_parent, char *out_name);
bool is_ext2_dir_empty(struct ext2_fs_info *fs, struct ext2_inode *dir_inode);

// end