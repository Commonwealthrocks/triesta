// flock.h
// last updated: 12/12/2026
#pragma once
#include "types.h"
#include "fs/vfs.h"
#include "posix/fcntl.h"
#define FLOCK_LOCK_SH 1
#define FLOCK_LOCK_EX 2
#define FLOCK_LOCK_NB 4
#define FLOCK_LOCK_UN 8
#define F_RDLCK 0
#define F_WRLCK 1
#define F_UNLCK 2
struct kflock
{
    i16 l_type_;
    i16 l_whence_;
    i64 l_start_;
    i64 l_len_;
    i32 l_pid_;
};
int flock__bsd(struct vfs_node *node, int op);
int flock__posix(struct vfs_node *node, int cmd, struct kflock *fl);
void flock__on_node_release(struct vfs_node *node);
void flock__on_fd_close(struct vfs_node *node, int tgid);
void flock__on_tgid_exit(int tgid);
u64 sys_flock_handler(u64 arg1, u64 arg2, u64 arg3);

// end