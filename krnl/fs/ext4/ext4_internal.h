// ext4_internal.h
// last updated: 26/12/2026
#pragma once
#include "fs/ext4.h"
#include "core/task.h"
#include "core/lock.h"
#define EXT4_EXT_MAGIC 0xF30AU
#define EXT4_EXT_MAX_LEN 32768U
#define EXT4_INCORE_MAX 4096
#define EXT4_MAX_SYMLINK_DEPTH 40
#define EXT4_INODE_RAW_CAP 256
struct ext4_extent_header
{
    u16 eh_magic_;
    u16 eh_entries_;
    u16 eh_max_;
    u16 eh_depth_;
    u32 eh_generation_;
} __attribute__((packed));
struct ext4_extent_idx
{
    u32 ei_block_;
    u32 ei_leaf_lo_;
    u16 ei_leaf_hi_;
    u16 ei_unused_;
} __attribute__((packed));
struct ext4_extent
{
    u32 ee_block_;
    u16 ee_len_;
    u16 ee_start_hi_;
    u32 ee_start_lo_;
} __attribute__((packed));
struct ext4_extent_tail
{
    u32 et_checksum_;
} __attribute__((packed));
struct ext4_dir_entry
{
    u32 inode_;
    u16 rec_len_;
    u8 name_len_;
    u8 file_type_;
    char name_[];
} __attribute__((packed));
struct ext4_dir_entry_tail
{
    u32 det_reserved_zero1_;
    u16 det_rec_len_;
    u8 det_reserved_zero2_;
    u8 det_reserved_ft_;
    u32 det_checksum_;
} __attribute__((packed));
struct ext4_incore_inode
{
    struct ext4_fs_info *fs_;
    u32 ino_;
    struct ext4_inode inode_;
    u8 raw_tail_[EXT4_INODE_RAW_CAP];
    int refcount_;
    bool is_dirty_;
    bool is_unlinked_;
    i16 hash_next_;
};
struct ext4_file_handle
{
    struct ext4_fs_info *fs_;
    u32 ino_;
    struct ext4_incore_inode *ic_;
};
extern struct kmutex ext4_lock__;
extern smp_spinlock_t ext4_icache_lock__;
extern struct ext4_incore_inode *ext4_icache__;
static inline u64 ext4__inode_size(const struct ext4_inode *in)
{
    u64 sz = (u64)in->i_size_lo_;
    if ((in->i_mode_ & EXT4_S_IFMT) == EXT4_S_IFREG)
        sz |= ((u64)in->i_size_high_ << 32);
    return sz;
}
static inline void ext4__inode_set_size(struct ext4_inode *in, u64 sz)
{
    in->i_size_lo_ = (u32)(sz & 0xFFFFFFFFULL);
    if ((in->i_mode_ & EXT4_S_IFMT) == EXT4_S_IFREG)
        in->i_size_high_ = (u32)(sz >> 32);
}
static inline u32 ext4__inode_uid(const struct ext4_inode *in)
{
    return (u32)in->i_uid_ | ((u32)in->i_uid_high_ << 16);
}
static inline u32 ext4__inode_gid(const struct ext4_inode *in)
{
    return (u32)in->i_gid_ | ((u32)in->i_gid_high_ << 16);
}
static inline void ext4__inode_set_uid(struct ext4_inode *in, u32 uid)
{
    in->i_uid_ = (u16)(uid & 0xFFFFU);
    in->i_uid_high_ = (u16)((uid >> 16) & 0xFFFFU);
}
static inline void ext4__inode_set_gid(struct ext4_inode *in, u32 gid)
{
    in->i_gid_ = (u16)(gid & 0xFFFFU);
    in->i_gid_high_ = (u16)((gid >> 16) & 0xFFFFU);
}
static inline bool is_ext4_fast_symlink(const struct ext4_inode *in)
{
    if ((in->i_mode_ & EXT4_S_IFMT) != EXT4_S_IFLNK)
        return false;
    if (in->i_flags_ & EXT4_FL_EXTENTS)
        return false;
    if (ext4__inode_size(in) > 60ULL)
        return false;
    if (in->i_blocks_lo_ == 0 && in->i_blocks_high_ == 0)
        return true;
    return (in->i_file_acl_lo_ != 0 || in->i_file_acl_high_ != 0) &&
           in->i_blocks_high_ == 0 && in->i_blocks_lo_ <= 8U;
}
static inline u32 ext4__dir_num_blks(const struct ext4_fs_info *fs, const struct ext4_inode *dir_in)
{
    u64 sz = ext4__inode_size(dir_in);
    u64 blks = (sz / (u64)fs->blk_sz_) + ((sz % (u64)fs->blk_sz_) ? 1ULL : 0ULL);
    if (blks > fs->blocks_count_)
        blks = fs->blocks_count_;
    if (blks > 4096ULL)
        blks = 4096ULL;
    return (u32)blks;
}
u32 ext4__crc32c_raw(u32 crc, const void *buf, usize len);
u32 ext4__crc32c_ino_seed(const struct ext4_fs_info *fs, u32 ino, u32 gen);
u32 ext4__sb_csum(const struct ext4_superblock *sb);
u16 ext4__bgd_csum(const struct ext4_fs_info *fs, u32 grp, const u8 *bgd_bytes);
u32 ext4__bitmap_csum(const struct ext4_fs_info *fs, const u8 *bmp, u32 bytes);
bool is_ext4_bmp_csum_ok(struct ext4_fs_info *fs, u32 grp, bool is_ino, const u8 *bmp, u32 bytes);
u32 ext4__inode_csum(const struct ext4_fs_info *fs, u32 ino, const u8 *raw, u32 raw_len);
bool is_ext4_inode_csum_ok(const struct ext4_fs_info *fs, u32 ino, const u8 *raw, u32 raw_len);
bool is_ext4_sb_valid(const struct ext4_superblock *sb, u64 *out_tot, u64 *out_free, u32 *out_blk_sz, u32 *out_ino_sz, u32 *out_desc_sz, u32 *out_ng, u32 *out_bgd_blks);
void ext4__extent_blk_csum_set(const struct ext4_fs_info *fs, u32 ino, u32 gen, u8 *blk);
bool is_ext4_extent_blk_csum_ok(const struct ext4_fs_info *fs, u32 ino, u32 gen, const u8 *blk);
void ext4__dir_blk_csum_set(const struct ext4_fs_info *fs, u32 ino, u32 gen, u8 *blk);
bool is_ext4_dir_blk_csum_ok(const struct ext4_fs_info *fs, u32 ino, u32 gen, const u8 *blk);
u8 *ext4__bgd_ptr(struct ext4_fs_info *fs, u32 grp);
u64 ext4__bgd_blk_bmp(struct ext4_fs_info *fs, u32 grp);
u64 ext4__bgd_ino_bmp(struct ext4_fs_info *fs, u32 grp);
u64 ext4__bgd_ino_tbl(struct ext4_fs_info *fs, u32 grp);
u32 ext4__bgd_free_blks(struct ext4_fs_info *fs, u32 grp);
u32 ext4__bgd_free_inos(struct ext4_fs_info *fs, u32 grp);
u32 ext4__bgd_used_dirs(struct ext4_fs_info *fs, u32 grp);
u16 ext4__bgd_flags(struct ext4_fs_info *fs, u32 grp);
void ext4__bgd_set_free_blks(struct ext4_fs_info *fs, u32 grp, u32 v);
void ext4__bgd_set_free_inos(struct ext4_fs_info *fs, u32 grp, u32 v);
void ext4__bgd_set_used_dirs(struct ext4_fs_info *fs, u32 grp, u32 v);
void ext4__bgd_set_flags(struct ext4_fs_info *fs, u32 grp, u16 v);
void ext4__bgd_set_bmp_csum(struct ext4_fs_info *fs, u32 grp, bool is_ino, u32 csum);
void ext4__bgd_mark_dirty(struct ext4_fs_info *fs, u32 grp);
int ext4__read_blk(struct ext4_fs_info *fs, u64 blk_num, u8 *buf);
int ext4__write_blk(struct ext4_fs_info *fs, u64 blk_num, const u8 *buf);
int ext4__read_blks(struct ext4_fs_info *fs, u64 blk_num, u32 cnt, u8 *buf);
int ext4__write_blks(struct ext4_fs_info *fs, u64 blk_num, u32 cnt, const u8 *buf);
int ext4__read_inode_raw(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *out, u8 *out_raw);
int ext4__write_inode_raw(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, const u8 *raw_tail);
int ext4__read_inode(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *out);
int ext4__write_inode(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in);
int ext4__flush_meta_locked(struct ext4_fs_info *fs);
u64 ext4__alloc_blk(struct ext4_fs_info *fs, u32 pref_grp);
u64 ext4__alloc_blk_run(struct ext4_fs_info *fs, u32 pref_grp, u32 max_cnt, u32 *out_cnt);
void ext4__free_blk(struct ext4_fs_info *fs, u64 blk_num);
u32 ext4__alloc_inode(struct ext4_fs_info *fs, u32 pref_grp, bool is_dir);
void ext4__free_inode(struct ext4_fs_info *fs, u32 ino, bool is_dir);
void ext4__inode_add_blocks(struct ext4_fs_info *fs, struct ext4_inode *in, i64 delta_fs_blks);
int ext4__map_blk_ro(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, u32 lblk, u64 *out_pblk, bool *out_unwritten);
int ext4__map_run_ro(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, u32 lblk, u32 max_blks, u64 *out_pblk, u32 *out_cnt, bool *out_unwritten);
int ext4__map_blk_alloc(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 lblk, u64 *out_pblk);
int ext4__write_run_alloc(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 lblk, u32 want_blks, const u8 *data, u32 *out_done_blks);
int ext4__trunc_blocks(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u32 keep_blks);
int ext4__inode_read_data(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, u64 off, u32 sz, u8 *buf);
int ext4__inode_write_data(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u64 off, u32 sz, const u8 *buf);
void ext4__inode_trunc_to(struct ext4_fs_info *fs, u32 ino, struct ext4_inode *in, u64 new_sz);
struct ext4_incore_inode *ext4__icache_acquire(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, const u8 *raw_tail);
struct ext4_incore_inode *ext4__icache_lookup_locked__(struct ext4_fs_info *fs, u32 ino);
void ext4__icache_drop_locked__(struct ext4_incore_inode *ic);
void ext4__icache_inval_fs(struct ext4_fs_info *fs);
int ext4__jbd2_recover(struct ext4_fs_info *fs);
bool is_ext4_perm_ok(const struct ext4_inode *in, u32 mask);
bool is_ext4_write_blocked(u32 flags, bool is_append);
u32 ext4__dir_lookup(struct ext4_fs_info *fs, u32 dir_ino, const struct ext4_inode *dir_in, const char *name, u8 *out_ft);
int ext4__dir_add_entry(struct ext4_fs_info *fs, u32 dir_ino, struct ext4_inode *dir_in, const char *name, u32 child_ino, u8 file_type);
int ext4__dir_rm_entry(struct ext4_fs_info *fs, u32 dir_ino, struct ext4_inode *dir_in, const char *name);
int ext4__dir_replace_entry(struct ext4_fs_info *fs, u32 dir_ino, struct ext4_inode *dir_in, const char *name, u32 new_ino, u8 new_ft);
bool is_ext4_dir_empty(struct ext4_fs_info *fs, u32 dir_ino, const struct ext4_inode *dir_in);
int ext4__init_dir_block(struct ext4_fs_info *fs, u32 dir_ino, u32 dir_gen, u32 parent_ino, u8 *blk);
int ext4__readlink_inode(struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in, char *out_buf, int max_len);
int ext4__resolve_path(struct ext4_fs_info *fs, const char *path, bool follow_last, u32 *out_ino, struct ext4_inode *out_in, u32 *out_parent_ino, char *out_last_comp);
int ext4__pcache_lookup(const struct ext4_fs_info *fs, const char *path, bool is_require_public, u32 *out_ino, u32 *out_parent_ino, struct ext4_inode *out_in);
void ext4__pcache_insert(const struct ext4_fs_info *fs, const char *path, u32 ino, u32 parent_ino, const struct ext4_inode *in, bool is_public_traverse);
void ext4__pcache_insert_neg(const struct ext4_fs_info *fs, const char *path, bool is_public_traverse);
void ext4__pcache_update_ino(const struct ext4_fs_info *fs, u32 ino, const struct ext4_inode *in);
void ext4__pcache_inval_prefix(const struct ext4_fs_info *fs, const char *prefix);
void ext4__pcache_inval_fs(const struct ext4_fs_info *fs);
int ext4__pcache_shrink(void);

// end