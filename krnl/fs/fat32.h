// fat32.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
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
struct vfs_fs_ops;
struct fat32_dirent_info
{
    char name_[64];
    u32 size_;
    bool is_dir_;
};
extern struct vfs_fs_ops fat32_fs_ops__;
int fat32__init(int drive);
int fat32__read_file(const char *path, u8 *out_buf);
int fat32__list_root(struct fat32_dir_entry **out_entries);
int fat32__mkdir(const char *path);
int fat32__unlink(const char *path);
int fat32__rename(const char *old_path, const char *new_path);
void fat32__inval_cache(void);
int fat32__open_node(const char *path, int flags, struct vfs_node **out_node);
int fat32__list_dir(const char *path, struct fat32_dirent_info *out_entries, int max_entries);
u32 fat32__resolve_path(const char *path, u32 *out_size, bool *out_is_dir);
struct fat32_bpb *fat32__fetch_bpb(void);

// end