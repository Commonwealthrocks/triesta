// vfs.h
// last updated: 27/12/2026
#pragma once
#include "types.h"
#include "core/lock.h"
#include "core/wait.h"
#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_RDWR 0x0002
#define O_CREAT 0x0040
#define O_EXCL 0x0080
#define O_TRUNC 0x0200
#define O_APPEND 0x0400
#define O_NONBLOCK 0x0800
#define O_DIRECTORY 0x10000
#define O_NOFOLLOW 0x20000
#define O_CLOEXEC 0x80000
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_DUPFD_CLOEXEC 1030
#define FD_CLOEXEC 1
#define MAX_FD 1024
#define VFS_PATH_MAX 4096
#define VFS_MOUNT_PATH_MAX 256
#define VFS_MAX_SYMLINK_DEPTH 40
#define TRIESTA_FL_IMMUTABLE 0x00000010U
#define TRIESTA_FL_APPEND 0x00000020U
#define TRIESTA_FL_NODUMP 0x00000040U
#define TRIESTA_FL_HIDDEN 0x00010000U
#define TRIESTA_FL_SYSTEM 0x00020000U
#define TRIESTA_FL_READONLY 0x00040000U
#define CHFLAGS_GET 0
#define CHFLAGS_SET 1
#define MNT_NOSUID 0x01U
#define MNT_NODEV 0x02U
#define MNT_RDONLY 0x04U
#define MNT_NOEXEC 0x08U
#define MNT_REMOUNT 0x10U
struct vfs_node;
struct vfs_mount;
struct stat;
typedef int (*vfs_read_fn)(struct vfs_node *node, u64 off, u32 sz, u8 *buf);
typedef int (*vfs_write_fn)(struct vfs_node *node, u64 off, u32 sz, const u8 *buf);
typedef void (*vfs_close_fn)(struct vfs_node *node);
typedef int (*vfs_ioctl_fn)(struct vfs_node *node, u64 req, void *arg);
typedef int (*vfs_truncate_fn)(struct vfs_node *node, u64 new_sz);
typedef int (*vfs_fchmod_fn)(struct vfs_node *node, u32 mode);
typedef int (*vfs_fchown_fn)(struct vfs_node *node, u32 uid, u32 gid);
typedef int (*vfs_stat_fn)(struct vfs_node *node, struct stat *out_st);
typedef u64 (*vfs_mmap_phys_fn)(struct vfs_node *node, u64 off);
typedef u32 (*vfs_poll_fn)(struct vfs_node *node);
struct vfs_node
{
    char name_[256];
    u32 flags_;
    u64 size_;
    u32 inode_;
    u64 position_;
    u32 mode_;
    u32 uid_;
    u32 gid_;
    u32 mtime_;
    u32 dev_;
    vfs_read_fn read_;
    vfs_write_fn write_;
    vfs_close_fn close_;
    vfs_ioctl_fn ioctl_;
    vfs_truncate_fn truncate_;
    vfs_fchmod_fn fchmod_;
    vfs_fchown_fn fchown_;
    vfs_stat_fn stat_;
    vfs_mmap_phys_fn mmap_phys_;
    vfs_poll_fn poll_;
    // 1 = pty master
    // 2 = pty slave
    // 0 = other
    int is_pty_;
    int is_socket_;
    int refcount_;
    u32 epoll_watch_cnt_;
    struct kmutex io_lock__;
    struct vfs_mount *mount_;
    char *vfs_path_;
    void *ptr_;
};
struct vfs_dirent
{
    char name_[256];
    u32 size_;
    bool is_dir_;
};
struct stat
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
struct vfs_fs_ops
{
    const char *name_;
    int (*mount_)(int drive, struct vfs_mount *mount);
    void (*unmount_)(struct vfs_mount *mount);
    void (*sync_)(struct vfs_mount *mount);
    int (*open_node_)(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node);
    int (*readdir_)(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries);
    int (*readdir_off_)(struct vfs_mount *mount, const char *path, u64 offset, struct vfs_dirent *entries, int max_entries);
    int (*mkdir_)(struct vfs_mount *mount, const char *path);
    int (*mkdir_mode_)(struct vfs_mount *mount, const char *path, u32 mode);
    int (*unlink_)(struct vfs_mount *mount, const char *path);
    int (*rename_)(struct vfs_mount *mount, const char *old_path, const char *new_path);
    int (*stat_)(struct vfs_mount *mount, const char *path, struct stat *out_st);
    int (*chmod_)(struct vfs_mount *mount, const char *path, u32 mode);
    int (*chown_)(struct vfs_mount *mount, const char *path, u32 uid, u32 gid);
    int (*get_flags_)(struct vfs_mount *mount, const char *path, u32 *out_flags);
    int (*set_flags_)(struct vfs_mount *mount, const char *path, u32 flags);
    int (*utime_)(struct vfs_mount *mount, const char *path, u32 atime, u32 mtime, bool is_follow);
    int (*link_)(struct vfs_mount *mount, const char *old_path, const char *new_path);
    int (*symlink_)(struct vfs_mount *mount, const char *target, const char *link_path);
    int (*readlink_)(struct vfs_mount *mount, const char *path, char *out_buf, int max_len);
    int (*lstat_)(struct vfs_mount *mount, const char *path, struct stat *out_st);
    int (*statvfs_)(struct vfs_mount *mount, u64 *out_bsize, u64 *out_blocks, u64 *out_bfree, u64 *out_bavail, u64 *out_files, u64 *out_ffree);
    int (*canon_path_)(struct vfs_mount *mount, const char *path, char *out_buf, int out_cap);
};
struct vfs_mount
{
    bool is_used_;
    u32 mount_id_;
    char mount_point_[VFS_MOUNT_PATH_MAX];
    char drive_label_[12];
    int drive_;
    struct vfs_fs_ops *ops_;
    void *fs_data_;
    u32 flags_;
    volatile u32 active_refs_;
};
void vfs__init(void);
char *vfs__path_alloc(void);
void vfs__path_free(char *buf);
void vfs__node_set_path(struct vfs_node *node, const char *path);
int vfs__resolve_canon(const char *path, bool follow_last, char *out_safe, int safe_cap);
int vfs__open(const char *path, int flags);
int vfs__read(int fd, u8 *buf, int count);
int vfs__write(int fd, const u8 *buf, int count);
int vfs__read_node(struct vfs_node *node, u8 *buf, int count);
int vfs__node_pread(struct vfs_node *node, u64 off, u8 *buf, int count);
int vfs__node_stat(struct vfs_node *node, struct stat *out_st);
int vfs__write_node(struct vfs_node *node, const u8 *buf, int count);
int vfs__seek(int fd, int off);
i64 vfs__seek2(int fd, i64 off, int whence);
struct vfs_node *vfs__open_node_abs(const char *safe_path, int flags);
struct vfs_node *vfs__open_node_detached(const char *path, int flags);
struct task;
int vfs__snapshot_task_fds(struct task *t, int *out_fds, char (*out_names)[64], u64 *out_pos, u64 *out_sz, int cap);
struct vfs_node *vfs__get_fd(int fd);
void vfs__rel_node(struct vfs_node *node);
int vfs__close(int fd);
int vfs__create(const char *path);
int vfs__dup2(int oldfd, int newfd);
int vfs__dup3(int oldfd, int newfd, int dup_flags);
int vfs__dup_min(int oldfd, int minfd, int cloexec);
int vfs__fcntl(int fd, int cmd, i64 arg);
int vfs__ftruncate(int fd, u64 length);
bool is_vfs_redirected(int fd);
int vfs__alloc_fd(struct vfs_node *node);
int vfs__install_fd(struct vfs_node *node, u8 fd_flags_val);
void vfs__clone_fds(struct vfs_node **dst_fds, u8 *dst_flags, struct vfs_node *const *src_fds, const u8 *src_flags);
void vfs__clone_fds_cloexec(struct vfs_node **dst_fds, u8 *dst_flags, struct vfs_node *const *src_fds, const u8 *src_flags);
void vfs__close_cloexec_cur(void);
int vfs__ioctl(int fd, u64 req, void *arg);
int vfs__readdir(const char *path, struct vfs_dirent *out_entries, int max_entries);
int vfs__readdir_off(const char *path, u64 offset, struct vfs_dirent *out_entries, int max_entries);
int vfs__chdir(const char *path);
const char *vfs__getcwd(void);
int vfs__norm_task_path(const char *in_path, const char *cwd, char *out_path, int out_sz);
struct vfs_mount *vfs__resolve_mount(const char *path, const char **out_rel_path);
struct vfs_mount *vfs__resolve_mount_ref(const char *path, const char **out_rel_path);
void vfs__mount_dec_ref(struct vfs_mount *m);
bool is_vfs_path_noexec(const char *safe_path);
bool has_vfs_nested_mount(const char *safe_path);
bool is_vfs_blk_mounted(int drive);
char *vfs__fetch_cur_cwd(void);
struct vfs_node **vfs__fetch_cur_fds(void);
void vfs__getcwd_win(char *out_buf, int buf_sz);
int vfs__mkdir(const char *path);
int vfs__mkdir_mode(const char *path, u32 mode);
int vfs__rmdir(const char *path);
int vfs__unlink(const char *path);
int vfs__rename(const char *old_path, const char *new_path);
int vfs__chmod(const char *path, u32 mode);
int vfs__fchmod(int fd, u32 mode);
int vfs__chown(const char *path, u32 uid, u32 gid);
int vfs__lchown(const char *path, u32 uid, u32 gid);
int vfs__fchown(int fd, u32 uid, u32 gid);
int vfs__pread_node(struct vfs_node *node, u8 *buf, int count, u64 off);
int vfs__pwrite_node(struct vfs_node *node, const u8 *buf, int count, u64 off);
int vfs__getflags(const char *path, u32 *out_flags);
int vfs__setflags(const char *path, u32 flags);
int vfs__utime(const char *path, u32 atime, u32 mtime);
int vfs__utime_ex(const char *path, u32 atime, u32 mtime, bool is_follow);
int vfs__access(const char *path, int mode);
int vfs__access_abs(const char *safe_path, int mode);
void vfs__sync(void);
int vfs__stat(const char *path, struct stat *out_st);
int vfs__stat_abs(const char *safe_path, struct stat *out_st);
int vfs__lstat(const char *path, struct stat *out_st);
int vfs__lstat_abs(const char *safe_path, struct stat *out_st);
int vfs__link(const char *old_path, const char *new_path);
int vfs__symlink(const char *target, const char *link_path);
int vfs__readlink(const char *path, char *out_buf, int max_len);
int vfs__fstat(int fd, struct stat *out_st);
int vfs__mount(const char *mount_point, int drive, struct vfs_fs_ops *ops);
int vfs__mount_blkdev(const char *dev_name, const char *mount_point, const char *fs_type);
int vfs__mount_blkdev_ex(const char *dev_name, const char *mount_point, const char *fs_type, u32 mnt_flags);
int vfs__unmount(const char *mount_point);
struct vfs_mount *vfs__fetch_root_mount(void);
struct vfs_mount *vfs__fetch_mount_by_path(const char *path);
int vfs__fetch_mounts(struct vfs_mount **out_mounts, int max_count);
int vfs__fetch_mounts_ref(struct vfs_mount **out_mounts, int max_count);
int vfs__bind_drive(struct vfs_mount *m, const char *opt_label);
void vfs__unbind_drive(struct vfs_mount *m);
int vfs__resolve_drive(const char *label, char *out_mp, int cap);
int vfs__match_drive_for_path(const char *canon_path, char *out_label, int label_cap, const char **out_rel);
struct vfs_mount *vfs__find_mount_by_drive(const char *label_or_id);
bool is_vfs_mount_alive(const struct vfs_mount *m, u32 mount_id);
u32 poll__eval_node(struct vfs_node *node, int fd, u32 req_events);
void poll__notify(void);
u64 poll__fetch_gen(void);
void poll__wait_gen(u64 seen_gen, bool has_timeout, u64 wake_tick);
u64 timerfd__next_wake_tick(struct vfs_node *node);
u32 vfs__fetch_unix_time(void);

// end