// pty.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#include "fs/vfs.h"
#include "core/wait.h"
#define MAX_PTYS 8
#define PTY_BUFFER_SIZE 8192
#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414
#define TCGETS 0x5401
#define TCSETS 0x5402
#define TIOCGPGRP 0x540F
#define TIOCSPGRP 0x5410
#define ICANON 0000002
#define ECHO 0000010
#define ISIG 0000001
#define IEXTEN 0100000
#define ONLCR 0000004
#define OPOST 0000001
#define IGNCR 0000200
#define ICRNL 0000400
#define IXON 0002000
#define CS8 0000060
#define CREAD 0000200
#define ECHOE 0000020
#define ECHOK 0000040
#define VINTR 0
#define VQUIT 1
#define VERASE 2
#define VKILL 3
#define VEOF 4
#define VTIME 5
#define VMIN 6
#define VWERASE 14
struct winsize
{
    u16 ws_row;
    u16 ws_col;
    u16 ws_xpixel;
    u16 ws_ypixel;
};
struct termios
{
    u32 c_iflag;
    u32 c_oflag;
    u32 c_cflag;
    u32 c_lflag;
    u8 c_cc[32];
};
struct pty_pair
{
    bool is_used_;
    int id_;
    u8 m2s_buf_[PTY_BUFFER_SIZE];
    int m2s_head_;
    int m2s_tail_;
    u8 s2m_buf_[PTY_BUFFER_SIZE];
    int s2m_head_;
    int s2m_tail_;
    struct winsize ws_;
    struct termios term_;
    bool is_master_closed_;
    bool is_slave_closed_;
    int fg_pid_;
    u32 owner_uid_;
    struct wait_queue slave_wait_;
    struct wait_queue master_wait_;
    smp_spinlock_t lock__;
};
void pty__init(void);
int mk_pty(int *out_master_fd, int *out_slave_fd);
bool is_pty_active(int id);
struct pty_pair *pty__fetch_by_id(int id);
struct vfs_node *mk_pty_slave_node(int id);
i16 pty__poll_events(struct vfs_node *node, i16 events);
u64 sys_openpty_handler(u64 arg1, u64 arg2, u64 arg3);

// end