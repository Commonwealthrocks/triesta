// stat.h
// last updated: 20/12/2026
#pragma once
#include <sys/types.h>
#include <time.h>
#define UTIME_NOW ((1L << 30) - 1L)
#define UTIME_OMIT ((1L << 30) - 2L)
#define S_IFMT 0xF000
#define S_IFSOCK 0xC000
#define S_IFLNK 0xA000
#define S_IFREG 0x8000
#define S_IFBLK 0x6000
#define S_IFDIR 0x4000
#define S_IFCHR 0x2000
#define S_IFIFO 0x1000
#define S_ISUID 04000
#define S_ISGID 02000
#define S_ISVTX 01000
#define S_IRWXU 00700
#define S_IRUSR 00400
#define S_IWUSR 00200
#define S_IXUSR 00100
#define S_IRWXG 00070
#define S_IRGRP 00040
#define S_IWGRP 00020
#define S_IXGRP 00010
#define S_IRWXO 00007
#define S_IROTH 00004
#define S_IWOTH 00002
#define S_IXOTH 00001
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m) (((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
struct stat
{
    __extension__ union
    {
        unsigned int size;
        off_t st_size;
    };
    int is_dir;
    __extension__ union
    {
        mode_t mode;
        mode_t st_mode;
    };
    __extension__ union
    {
        uid_t uid;
        uid_t st_uid;
    };
    __extension__ union
    {
        gid_t gid;
        gid_t st_gid;
    };
    __extension__ union
    {
        unsigned int mtime;
        time_t st_mtime;
    };
    dev_t st_dev;
    ino_t st_ino;
    nlink_t st_nlink;
    time_t st_atime;
    time_t st_ctime;
    blksize_t st_blksize;
    blkcnt_t st_blocks;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
    dev_t st_rdev;
};
#ifdef __cplusplus
extern "C"
{
#endif
#ifndef _LIBC_STAT_COMPAT_IMPL
    int stat(const char *path, struct stat *buf) __asm__("__stat_ts2");
    int fstat(int fd, struct stat *buf) __asm__("__fstat_ts2");
    int lstat(const char *path, struct stat *buf) __asm__("__lstat_ts2");
    int fstatat(int dirfd, const char *pathname, struct stat *buf, int flags) __asm__("__fstatat_ts2");
#else
int stat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
int lstat(const char *path, struct stat *buf);
int fstatat(int dirfd, const char *pathname, struct stat *buf, int flags);
int __stat_ts(const char *path, struct stat *buf);
int __fstat_ts(int fd, struct stat *buf);
int __lstat_ts(const char *path, struct stat *buf);
int __fstatat_ts(int dirfd, const char *pathname, struct stat *buf, int flags);
int __stat_ts2(const char *path, struct stat *buf);
int __fstat_ts2(int fd, struct stat *buf);
int __lstat_ts2(const char *path, struct stat *buf);
int __fstatat_ts2(int dirfd, const char *pathname, struct stat *buf, int flags);
#endif
    mode_t umask(mode_t mask);
    int chmod(const char *path, mode_t mode);
    int fchmod(int fd, mode_t mode);
    int mkdir(const char *path, mode_t mode);
    int mkdirat(int dirfd, const char *pathname, mode_t mode);
    int mkfifo(const char *path, mode_t mode);
    int mknod(const char *path, mode_t mode, dev_t dev);
    int chown(const char *path, uid_t owner, gid_t group);
// triestaos / ext2 inode file flags
#define TRIESTA_FL_IMMUTABLE 0x00000010U
#define TRIESTA_FL_APPEND 0x00000020U
#define TRIESTA_FL_NODUMP 0x00000040U
#define TRIESTA_FL_HIDDEN 0x00010000U
#define TRIESTA_FL_SYSTEM 0x00020000U
#define TRIESTA_FL_READONLY 0x00040000U
    int getflags(const char *path, unsigned int *out_flags);
    int setflags(const char *path, unsigned int flags);
    int utimensat(int dirfd, const char *pathname, const struct timespec times[2], int flags);
    int futimens(int fd, const struct timespec times[2]);
#ifdef __cplusplus
}
#endif

// end