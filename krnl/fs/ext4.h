// ext4.h
// last updated: 23/12/2026
#pragma once
#include "vfs.h"
#include "core/lock.h"
#include "core/wait.h"
#define EXT4_MAGIC 0xEF53U
#define EXT4_VALID_FS 0x0001U
#define EXT4_ERROR_FS 0x0002U
#define EXT4_ROOT_INO 2U
#define EXT4_FT_UNKNOWN 0U
#define EXT4_FT_REG_FILE 1U
#define EXT4_FT_DIR 2U
#define EXT4_FT_CHRDEV 3U
#define EXT4_FT_BLKDEV 4U
#define EXT4_FT_FIFO 5U
#define EXT4_FT_SOCK 6U
#define EXT4_FT_SYMLINK 7U
#define EXT4_FT_DIR_CSUM 0xDEU
#define EXT4_S_IFMT 0xF000U
#define EXT4_S_IFSOCK 0xC000U
#define EXT4_S_IFLNK 0xA000U
#define EXT4_S_IFREG 0x8000U
#define EXT4_S_IFBLK 0x6000U
#define EXT4_S_IFDIR 0x4000U
#define EXT4_S_IFCHR 0x2000U
#define EXT4_S_IFIFO 0x1000U
#define EXT4_COMPAT_DIR_PREALLOC 0x0001U
#define EXT4_COMPAT_HAS_JOURNAL 0x0004U
#define EXT4_COMPAT_EXT_ATTR 0x0008U
#define EXT4_COMPAT_RESIZE_INO 0x0010U
#define EXT4_COMPAT_DIR_INDEX 0x0020U
#define EXT4_INCOMPAT_COMPRESSION 0x0001U
#define EXT4_INCOMPAT_FILETYPE 0x0002U
#define EXT4_INCOMPAT_RECOVER 0x0004U
#define EXT4_INCOMPAT_JOURNAL_DEV 0x0008U
#define EXT4_INCOMPAT_META_BG 0x0010U
#define EXT4_INCOMPAT_EXTENTS 0x0040U
#define EXT4_INCOMPAT_64BIT 0x0080U
#define EXT4_INCOMPAT_MMP 0x0100U
#define EXT4_INCOMPAT_FLEX_BG 0x0200U
#define EXT4_INCOMPAT_EA_INODE 0x0400U
#define EXT4_INCOMPAT_DIRDATA 0x1000U
#define EXT4_INCOMPAT_CSUM_SEED 0x2000U
#define EXT4_INCOMPAT_LARGEDIR 0x4000U
#define EXT4_INCOMPAT_INLINE_DATA 0x8000U
#define EXT4_INCOMPAT_ENCRYPT 0x10000U
#define EXT4_INCOMPAT_SUPPORTED (EXT4_INCOMPAT_FILETYPE | EXT4_INCOMPAT_RECOVER | EXT4_INCOMPAT_EXTENTS | EXT4_INCOMPAT_64BIT | EXT4_INCOMPAT_FLEX_BG | EXT4_INCOMPAT_CSUM_SEED)
#define EXT4_RO_COMPAT_SPARSE_SUPER 0x0001U
#define EXT4_RO_COMPAT_LARGE_FILE 0x0002U
#define EXT4_RO_COMPAT_BTREE_DIR 0x0004U
#define EXT4_RO_COMPAT_HUGE_FILE 0x0008U
#define EXT4_RO_COMPAT_GDT_CSUM 0x0010U
#define EXT4_RO_COMPAT_DIR_NLINK 0x0020U
#define EXT4_RO_COMPAT_EXTRA_ISIZE 0x0040U
#define EXT4_RO_COMPAT_QUOTA 0x0100U
#define EXT4_RO_COMPAT_BIGALLOC 0x0200U
#define EXT4_RO_COMPAT_METADATA_CSUM 0x0400U
#define EXT4_RO_COMPAT_READONLY 0x1000U
#define EXT4_RO_COMPAT_PROJECT 0x2000U
#define EXT4_RO_COMPAT_RW_SUPPORTED (EXT4_RO_COMPAT_SPARSE_SUPER | EXT4_RO_COMPAT_LARGE_FILE | EXT4_RO_COMPAT_HUGE_FILE | EXT4_RO_COMPAT_GDT_CSUM | EXT4_RO_COMPAT_DIR_NLINK | EXT4_RO_COMPAT_EXTRA_ISIZE | EXT4_RO_COMPAT_METADATA_CSUM)
#define EXT4_FL_IMMUTABLE 0x00000010U
#define EXT4_FL_APPEND 0x00000020U
#define EXT4_FL_NODUMP 0x00000040U
#define EXT4_FL_INDEX 0x00001000U
#define EXT4_FL_HUGE_FILE 0x00040000U
#define EXT4_FL_EXTENTS 0x00080000U
#define EXT4_BG_INODE_UNINIT 0x0001U
#define EXT4_BG_BLOCK_UNINIT 0x0002U
#define EXT4_BG_INODE_ZEROED 0x0004U
struct ext4_superblock
{
    u32 s_inodes_count_;
    u32 s_blocks_count_lo_;
    u32 s_r_blocks_count_lo_;
    u32 s_free_blocks_count_lo_;
    u32 s_free_inodes_count_;
    u32 s_first_data_block_;
    u32 s_log_block_size_;
    u32 s_log_cluster_size_;
    u32 s_blocks_per_group_;
    u32 s_clusters_per_group_;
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
    u32 s_algorithm_usage_bitmap_;
    u8 s_prealloc_blocks_;
    u8 s_prealloc_dir_blocks_;
    u16 s_reserved_gdt_blocks_;
    u8 s_journal_uuid_[16];
    u32 s_journal_inum_;
    u32 s_journal_dev_;
    u32 s_last_orphan_;
    u32 s_hash_seed_[4];
    u8 s_def_hash_version_;
    u8 s_jnl_backup_type_;
    u16 s_desc_size_;
    u32 s_default_mount_opts_;
    u32 s_first_meta_bg_;
    u32 s_mkfs_time_;
    u32 s_jnl_blocks_[17];
    u32 s_blocks_count_hi_;
    u32 s_r_blocks_count_hi_;
    u32 s_free_blocks_count_hi_;
    u16 s_min_extra_isize_;
    u16 s_want_extra_isize_;
    u32 s_flags_;
    u16 s_raid_stride_;
    u16 s_mmp_interval_;
    u64 s_mmp_block_;
    u32 s_raid_stripe_width_;
    u8 s_log_groups_per_flex_;
    u8 s_checksum_type_;
    u16 s_reserved_pad_;
    u64 s_kbytes_written_;
    u32 s_snapshot_inum_;
    u32 s_snapshot_id_;
    u64 s_snapshot_r_blocks_count_;
    u32 s_snapshot_list_;
    u32 s_error_count_;
    u32 s_first_error_time_;
    u32 s_first_error_ino_;
    u64 s_first_error_block_;
    u8 s_first_error_func_[32];
    u32 s_first_error_line_;
    u32 s_last_error_time_;
    u32 s_last_error_ino_;
    u32 s_last_error_line_;
    u64 s_last_error_block_;
    u8 s_last_error_func_[32];
    u8 s_mount_opts_[64];
    u32 s_usr_quota_inum_;
    u32 s_grp_quota_inum_;
    u32 s_overhead_blocks_;
    u32 s_backup_bgs_[2];
    u8 s_encrypt_algos_[4];
    u8 s_encrypt_pw_salt_[16];
    u32 s_lpf_ino_;
    u32 s_prj_quota_inum_;
    u32 s_checksum_seed_;
    u32 s_reserved_[98];
    u32 s_checksum_;
} __attribute__((packed));
struct ext4_bgd
{
    u32 bg_block_bitmap_lo_;
    u32 bg_inode_bitmap_lo_;
    u32 bg_inode_table_lo_;
    u16 bg_free_blocks_count_lo_;
    u16 bg_free_inodes_count_lo_;
    u16 bg_used_dirs_count_lo_;
    u16 bg_flags_;
    u32 bg_exclude_bitmap_lo_;
    u16 bg_block_bitmap_csum_lo_;
    u16 bg_inode_bitmap_csum_lo_;
    u16 bg_itable_unused_lo_;
    u16 bg_checksum_;
    u32 bg_block_bitmap_hi_;
    u32 bg_inode_bitmap_hi_;
    u32 bg_inode_table_hi_;
    u16 bg_free_blocks_count_hi_;
    u16 bg_free_inodes_count_hi_;
    u16 bg_used_dirs_count_hi_;
    u16 bg_itable_unused_hi_;
    u32 bg_exclude_bitmap_hi_;
    u16 bg_block_bitmap_csum_hi_;
    u16 bg_inode_bitmap_csum_hi_;
    u32 bg_reserved_;
} __attribute__((packed));
struct ext4_inode
{
    u16 i_mode_;
    u16 i_uid_;
    u32 i_size_lo_;
    u32 i_atime_;
    u32 i_ctime_;
    u32 i_mtime_;
    u32 i_dtime_;
    u16 i_gid_;
    u16 i_links_count_;
    u32 i_blocks_lo_;
    u32 i_flags_;
    u32 i_osd1_;
    u32 i_block_[15];
    u32 i_generation_;
    u32 i_file_acl_lo_;
    u32 i_size_high_;
    u32 i_obso_faddr_;
    u16 i_blocks_high_;
    u16 i_file_acl_high_;
    u16 i_uid_high_;
    u16 i_gid_high_;
    u16 i_checksum_lo_;
    u16 i_reserved_;
    u16 i_extra_isize_;
    u16 i_checksum_hi_;
    u32 i_ctime_extra_;
    u32 i_mtime_extra_;
    u32 i_atime_extra_;
    u32 i_crtime_;
    u32 i_crtime_extra_;
    u32 i_version_hi_;
    u32 i_projid_;
} __attribute__((packed));
struct ext4_fs_info
{
    int drive_;
    struct kmutex lock_;
    struct ext4_superblock sb_;
    u32 blk_sz_;
    u32 sects_per_blk_;
    u32 num_groups_;
    u32 inode_sz_;
    u32 desc_sz_;
    u64 blocks_count_;
    u64 free_blocks_count_;
    u32 csum_seed_;
    bool has_csum_;
    bool has_64bit_;
    bool has_extents_;
    bool has_gdt_csum_;
    bool is_ro_forced_;
    u32 bgd_blocks_cnt_;
    u32 last_alloc_grp_;
    bool is_sb_dirty_;
    u8 *bgd_raw_;
    u8 *bgd_dirty_;
    u8 *dir_scratch_;
    u8 *bmp_scratch_;
    u8 *io_scratch_;
    u8 *ext_scratch_;
};
extern struct vfs_fs_ops ext4_fs_ops__;
void ext4__invalidate_drive(int drive);
bool is_ext4_canon_cached(struct vfs_mount *mount, const char *rel_path, bool is_follow_last);

// end