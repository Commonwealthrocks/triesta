// fat32.h
// last updated: 26/12/2026
#pragma once
#include "types.h"
#include "core/lock.h"
#include "core/wait.h"
struct fat32_bpb
{
    u8 jmp_[3];
    char oem_name_[8];
    u16 bytes_per_sector_;
    u8 sectors_per_cluster_;
    u16 reserved_sectors_;
    u8 num_fats_;
    u16 root_dir_entries_;
    u16 total_sectors_16_;
    u8 media_descriptor_;
    u16 sectors_per_fat_16_;
    u16 sectors_per_track_;
    u16 num_heads_;
    u32 hidden_sectors_;
    u32 total_sectors_32_;
    u32 sectors_per_fat_32_;
    u16 ext_flags_;
    u16 fs_version_;
    u32 root_cluster_;
    u16 fs_info_sector_;
    u16 backup_boot_sector_;
    u8 reserved_[12];
    u8 drive_number_;
    u8 reserved1_;
    u8 boot_signature_;
    u32 volume_id_;
    char volume_label_[11];
    char fs_type_[8];
} __attribute__((packed));
struct fat32_dir_entry
{
    char name_[11];
    u8 attr_;
    u8 nt_reserved_;
    u8 creation_time_tenths_;
    u16 creation_time_;
    u16 creation_date_;
    u16 last_access_date_;
    u16 cluster_high_;
    u16 last_mod_time_;
    u16 last_mod_date_;
    u16 cluster_low_;
    u32 file_size_;
} __attribute__((packed));
struct fat32_lfn_entry
{
    u8 order_;
    u16 name1_[5];
    u8 attr_;
    u8 type_;
    u8 checksum_;
    u16 name2_[6];
    u16 zero_;
    u16 name3_[2];
} __attribute__((packed));
#define FAT_ATTR_READ_ONLY 0x01
#define FAT_ATTR_HIDDEN 0x02
#define FAT_ATTR_SYSTEM 0x04
#define FAT_ATTR_VOLUME_ID 0x08
#define FAT_ATTR_DIRECTORY 0x10
#define FAT_ATTR_ARCHIVE 0x20
#define FAT_ATTR_LFN (FAT_ATTR_READ_ONLY | FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM | FAT_ATTR_VOLUME_ID)
struct vfs_node;
struct vfs_mount;
struct vfs_fs_ops;
struct fat32_dirent_info
{
    char name_[256];
    u32 size_;
    bool is_dir_;
};
struct fat32_path_cache_ent
{
    char path_[256];
    u32 cluster_;
    u32 ino_;
    u32 size_;
    bool is_dir_;
};
#define FAT32_OPEN_CL_MAX 512
struct fat32_open_cl
{
    u32 start_cl_;
    int refs_;
    bool is_unlinked_;
};
struct fat32_fs_info
{
    int drive_;
    struct kmutex lock_;
    u32 mount_uid_;
    struct fat32_bpb bpb_;
    u32 fat_start_lba_;
    u32 data_start_lba_;
    u32 root_cluster_;
    u32 total_clusters_;
    u32 free_clusters_;
    u32 next_free_hint_;
    bool has_fsinfo_;
    u32 cached_fat_sec_;
    u8 fat_sec_buf_[512];
    u32 cached_cl_;
    u8 *cached_buf_;
    struct fat32_path_cache_ent path_cache_[16];
    struct fat32_open_cl open_cl_[FAT32_OPEN_CL_MAX];
};
extern struct vfs_fs_ops fat32_fs_ops__;

// end