// unistd_internal.h
// last updated: 20/12/2026
#pragma once
#define _LIBC_STAT_COMPAT_IMPL
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
extern i64 __syscall_ret(i64 ret);
extern i64 __syscall_keep_ret(i64 ret);
struct __triesta_kstat
{
    u64 size_;
    int is_dir_;
    u32 mode_;
    u32 uid_;
    u32 gid_;
    u32 mtime_;
    u32 st_dev_;
    u32 st_ino_;
    u32 st_nlink_;
};
void __fill_stat_from_kstat(struct stat *out_st, const struct __triesta_kstat *kst, bool should_fill_ts, bool should_fill_rdev);
bool __fd_fetch_path(int fd, char *out_buf, usize out_sz);
int __resolve_at_path(int dirfd, const char *pathname, char *out_buf, usize out_sz);

// end