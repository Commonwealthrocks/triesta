// hwfs_internal.h
// last updated: 01/12/2026
#pragma once
#include "fs/hwfs.h"
struct hw_buf
{
    char *data_;
    u32 len_;
    u32 cap_;
};
typedef int (*hw_write_fn)(const char *sub, const u8 *buf, u32 sz);
void hw__buf_app(struct hw_buf *hb, const char *s);
void hw__buf_u64(struct hw_buf *hb, u64 v, int base, int pad, bool up);
void hw__buf_ip(struct hw_buf *hb, u32 ip);
int hw__strcasecmp(const char *a, const char *b);
int hw__add_dir_hdr(struct vfs_dirent *entries, int max_entries);
void hw__add_ent(struct vfs_dirent *entries, int max_entries, int *io_cnt, const char *name, bool is_dir);
int hw__parse_ip(const char *s, u32 *out_ip);
int hwfs__cpu_read(const char *sub, struct hw_buf *out);
int hwfs__cpu_stat(const char *sub, struct stat *st);
int hwfs__cpu_readdir(const char *sub, struct vfs_dirent *entries, int max_entries);
int hwfs__pci_read(const char *sub, struct hw_buf *out);
int hwfs__pci_stat(const char *sub, struct stat *st);
int hwfs__pci_readdir(const char *sub, struct vfs_dirent *entries, int max_entries);
int hwfs__blk_read(const char *sub, struct hw_buf *out);
int hwfs__blk_write(const char *sub, const u8 *buf, u32 sz);
int hwfs__blk_stat(const char *sub, struct stat *st, hw_write_fn *out_wr);
int hwfs__blk_readdir(const char *sub, struct vfs_dirent *entries, int max_entries);
int hwfs__net_read(const char *sub, struct hw_buf *out);
int hwfs__net_write(const char *sub, const u8 *buf, u32 sz);
int hwfs__net_stat(const char *sub, struct stat *st, hw_write_fn *out_wr);
int hwfs__net_readdir(const char *sub, struct vfs_dirent *entries, int max_entries);
int hwfs__screen_read(const char *sub, struct hw_buf *out);
int hwfs__screen_stat(const char *sub, struct stat *st);
int hwfs__screen_readdir(const char *sub, struct vfs_dirent *entries, int max_entries);
int hwfs__power_read(const char *sub, struct hw_buf *out);
int hwfs__power_write(const char *sub, const u8 *buf, u32 sz);
int hwfs__power_stat(const char *sub, struct stat *st, hw_write_fn *out_wr);
int hwfs__power_readdir(const char *sub, struct vfs_dirent *entries, int max_entries);
int hwfs__kern_read(const char *sub, struct hw_buf *out);
int hwfs__kern_write(const char *sub, const u8 *buf, u32 sz);
int hwfs__kern_stat(const char *sub, struct stat *st, hw_write_fn *out_wr);
int hwfs__kern_readdir(const char *sub, struct vfs_dirent *entries, int max_entries);

// end