// ext2.h
// last updated: 23/12/2026
#pragma once
#include "vfs.h"
#include "core/lock.h"
#include "core/wait.h"
#define EXT2_MAGIC 0xEF53
#define EXT2_FT_UNKNOWN 0
#define EXT2_FT_REG_FILE 1
#define EXT2_FT_DIR 2
#define EXT2_FT_CHRDEV 3
#define EXT2_FT_BLKDEV 4
#define EXT2_FT_FIFO 5
#define EXT2_FT_SOCK 6
#define EXT2_FT_SYMLINK 7
#define EXT2_S_IFMT 0xF000
#define EXT2_S_IFSOCK 0xC000
#define EXT2_S_IFLNK 0xA000
#define EXT2_S_IFREG 0x8000
#define EXT2_S_IFBLK 0x6000
#define EXT2_S_IFDIR 0x4000
#define EXT2_S_IFCHR 0x2000
#define EXT2_S_IFIFO 0x1000
#define EXT2_ROOT_INO 2
struct ext2_superblock
{
    u32 s_inodes_count_;
    u32 s_blocks_count_;
    u32 s_r_blocks_count_;
    u32 s_free_blocks_count_;
    u32 s_free_inodes_count_;
    u32 s_first_data_block_;
    u32 s_log_block_size_;
    u32 s_log_frag_size_;
    u32 s_blocks_per_group_;
    u32 s_frags_per_group_;
    u32 s_inodes_per_group_;
    u32 s_mtime_;
    u32 s_wtime_;
    u16 s_mnt_count_;
    u16 s_max_mnt_count_;
    u16 s_magic_;
    u16 s_state_;
    u16 s_errors_;
    u16 s_minor_rev_level_;
    u32 s_lastcheck_;
    u32 s_checkinterval_;
    u32 s_creator_os_;
    u32 s_rev_level_;
    u16 s_def_resuid_;
    u16 s_def_resgid_;
    u32 s_first_ino_;
    u16 s_inode_size_;
    u16 s_block_group_nr_;
    u32 s_feature_compat_;
    u32 s_feature_incompat_;
    u32 s_feature_ro_compat_;
    u8 s_uuid_[16];
    char s_volume_name_[16];
    char s_last_mounted_[64];
    u32 s_algo_bitmap_;
    u8 s_prealloc_blocks_;
    u8 s_prealloc_dir_blocks_;
    u16 s_padding1_;
    u8 s_reserved_[816];
} __attribute__((packed));
struct ext2_bgd
{
    u32 bg_block_bitmap_;
    u32 bg_inode_bitmap_;
    u32 bg_inode_table_;
    u16 bg_free_blocks_count_;
    u16 bg_free_inodes_count_;
    u16 bg_used_dirs_count_;
    u16 bg_pad_;
    u8 bg_reserved_[12];
} __attribute__((packed));
struct ext2_inode
{
    u16 i_mode_;
    u16 i_uid_;
    u32 i_size_;
    u32 i_atime_;
    u32 i_ctime_;
    u32 i_mtime_;
    u32 i_dtime_;
    u16 i_gid_;
    u16 i_links_count_;
    u32 i_blocks_;
    u32 i_flags_;
    u32 i_osd1_;
    u32 i_block_[15];
    u32 i_generation_;
    u32 i_file_acl_;
    u32 i_dir_acl_;
    u32 i_faddr_;
    u8 i_osd2_[12];
} __attribute__((packed));
struct ext2_dir_entry_2
{
    u32 inode_;
    u16 rec_len_;
    u8 name_len_;
    u8 file_type_;
    char name_[];
} __attribute__((packed));
struct ext2_fs_info
{
    int drive_;
    struct kmutex lock_;
    struct ext2_superblock sb_;
    u32 blk_sz_;
    u32 sects_per_blk_;
    u32 num_groups_;
    u32 inode_sz_;
    u32 bgd_blocks_cnt_;
    u32 last_alloc_grp_;
    bool is_sb_dirty_;
    struct ext2_bgd *bgd_;
    u8 *bgd_dirty_;
    u8 *dir_scratch_;
    u8 *bmp_scratch_;
    u8 *ind_scratch_;
};
extern struct vfs_fs_ops ext2_fs_ops__;
bool is_ext2_canon_cached(struct vfs_mount *mount, const char *rel_path, bool is_follow_last);

// end