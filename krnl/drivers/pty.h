// pty.h
// last updated: 01/12/2026
#pragma once
#include "types.h"
#include "fs/vfs.h"
#include "core/wait.h"
#include "posix/termios.h"
#define MAX_PTYS 8
#define PTY_BUFFER_SIZE 16384
struct pty_pair
{
    bool is_used_;
    int id_;
    u8 m2s_buf_[PTY_BUFFER_SIZE];
    u8 m2s_eof_[PTY_BUFFER_SIZE];
    int m2s_head_;
    int m2s_tail_;
    u8 s2m_buf_[PTY_BUFFER_SIZE];
    int s2m_head_;
    int s2m_tail_;
    struct winsize ws_;
    struct termios term_;
    int master_refs_;
    int slave_refs_;
    bool is_locked_;
    int fg_pid_;
    u32 owner_uid_;
    struct wait_queue slave_wait_;
    struct wait_queue master_wait_;
    smp_spinlock_t lock__;
};
void pty__init(void);
int mk_pty(int *out_master_fd, int *out_slave_fd);
int pty__alloc_ptmx(struct vfs_node **out_master_node);
bool is_pty_active(int id);
bool is_pty_slave_unlocked(int id);
struct pty_pair *pty__fetch_by_id(int id);
struct vfs_node *mk_pty_slave_node(int id);
i16 pty__poll_events(struct vfs_node *node, i16 events);
u64 sys_openpty_handler(u64 arg1, u64 arg2, u64 arg3);

// end