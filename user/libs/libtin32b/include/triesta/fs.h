// fs.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_OPEN_READ (1U << 0)
#define TIN_OPEN_WRITE (1U << 1)
#define TIN_OPEN_CREAT (1U << 2)
#define TIN_OPEN_EXCL (1U << 3)
#define TIN_OPEN_TRUNC (1U << 4)
#define TIN_OPEN_APPEND (1U << 5)
#define TIN_OPEN_NOFOLLOW (1U << 6)
#define TIN_OPEN_STAT_ONLY (1U << 7)
#define TIN_OPEN_DIR (1U << 8)
    typedef struct tin_stat
    {
        usize size_;
        u64 st_size_;
        u32 mode_;
        u32 uid_;
        u32 gid_;
        u32 mtime_;
        u32 dev_;
        u32 ino_;
        u32 is_dir_;
        u32 is_symlink_;
    } tin_stat;
    typedef struct tin_statvfs
    {
        usize size_;
        u64 bsize_;
        u64 blocks_;
        u64 bfree_;
        u64 inodes_;
        u64 ifree_;
    } tin_statvfs;
    typedef struct tin_fs_dirent
    {
        char name_[64];
        u32 size_;
        u32 is_dir_;
    } tin_fs_dirent;
    tin_status tin_fs_open(tin_handle dir, const char *path, usize path_len, u32 flags, tin_rights rights, u32 mode, tin_handle *out_h);
    tin_status tin_fs_open_abs(const char *path, usize path_len, u32 flags, tin_rights rights, u32 mode, tin_handle *out_h);
    tin_status tin_fs_stat(tin_handle h, tin_stat *out_st);
    tin_status tin_fs_statvfs(tin_handle h, tin_statvfs *out_sv);
    tin_status tin_fs_readdir(tin_handle dir, tin_fs_dirent *out_entries, usize cap, u64 *cookie, usize *out_n);
    tin_status tin_fs_mkdir(tin_handle dir, const char *path, usize path_len, u32 mode);
    tin_status tin_fs_unlink(tin_handle dir, const char *path, usize path_len);
    tin_status tin_fs_rename(tin_handle old_dir, const char *old_path, usize old_len, tin_handle new_dir, const char *new_path, usize new_len);
    tin_status tin_fs_link(tin_handle old_dir, const char *old_path, usize old_len, tin_handle new_dir, const char *new_path, usize new_len);
    tin_status tin_fs_symlink(const char *target, usize target_len, tin_handle link_dir, const char *link_path, usize link_len);
    tin_status tin_fs_readlink(tin_handle dir, const char *path, usize path_len, char *out_buf, usize cap, usize *out_len);
    tin_status tin_fs_truncate(tin_handle h, u64 length);
    tin_status tin_fs_sync(tin_handle h);
    tin_status tin_fs_chmod(tin_handle dir, const char *path, usize path_len, u32 mode);
    tin_status tin_fs_chown(tin_handle dir, const char *path, usize path_len, u32 uid, u32 gid);
    tin_status tin_fs_chflags(tin_handle dir, const char *path, usize path_len, u32 flags);
    tin_status tin_file_read_all_abs(const char *path, usize path_len, void **out_buf, usize *out_size);
    tin_status tin_file_write_all_abs(const char *path, usize path_len, const void *data, usize size);
#ifdef __cplusplus
}
#endif

// end