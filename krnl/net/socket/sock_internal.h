// sock_internal.h
// last updated: 22/12/2026
#pragma once
#include "net/socket.h"
#include "posix/errno.h"
#include "posix/fcntl.h"
#include "core/task.h"
#include "core/lock.h"
#include "core/wait.h"
#include "fs/vfs.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#define POLLIN_BIT 0x001
#define POLLOUT_BIT 0x004
#define POLLERR_BIT 0x008
#define POLLHUP_BIT 0x010
#define POLLNVAL_BIT 0x020
#define POLLRDHUP_BIT 0x2000
#define UNIX_SOCK_BUF_SIZE 16384
#define UNIX_MAX_PASS_FDS 16
#define UNIX_MAX_FD_MSGS 16
#define UNIX_BACKLOG_MAX 16
struct unix_fd_msg
{
    int count_;
    u64 byte_pos_;
    struct vfs_node *nodes_[UNIX_MAX_PASS_FDS];
};
struct unix_buf
{
    int head_;
    int tail_;
    u64 rd_seq_;
    u64 wr_seq_;
    bool is_shut_rd_;
    bool is_shut_wr_;
    u8 data_[UNIX_SOCK_BUF_SIZE];
    struct unix_fd_msg fd_msgs_[UNIX_MAX_FD_MSGS];
    int fd_head_;
    int fd_tail_;
};
struct unix_pair
{
    // locked: protects end_ and open_mask_ ->
    smp_spinlock_t lock__;
    struct wait_queue wq_;
    struct unix_buf end_[2];
    struct krnl_ucred cred_[2];
    int open_mask_;
};
struct unix_listener
{
    smp_spinlock_t lock__;
    char path_[256];
    u32 dev_;
    u32 ino_;
    struct vfs_node *marker_node_;
    bool is_listening_;
    bool is_closed_;
    int refcount_;
    int backlog_;
    struct krnl_ucred cred_;
    struct unix_pair *queue_[UNIX_BACKLOG_MAX];
    int q_head_;
    int q_tail_;
    int q_cnt_;
    struct wait_queue accept_wq_;
    struct wait_queue connect_wq_;
    struct unix_listener *next_;
};
struct krnl_socket
{
    smp_spinlock_t lock__;
    int domain_;
    int type_;
    int protocol_;
    int net_idx_;
    u32 net_gen_;
    bool is_bound_;
    u32 local_ip_;
    u16 local_port_;
    bool is_connected_;
    bool has_conn_in_prog_;
    u32 remote_ip_;
    u16 remote_port_;
    bool is_reuseaddr_;
    bool is_keepalive_;
    bool is_nodelay_;
    int last_error_;
    struct unix_pair *unix_pair_;
    int unix_side_;
    struct unix_listener *unix_listener_;
    char unix_peer_path_[256];
};
bool has_sock_signal(void);
static inline int sock__snap_tcp(struct krnl_socket *ks, u32 *out_gen)
{
    irq_flags_t f;
    spin_lock_irqsave(&ks->lock__, &f);
    int idx = ks->net_idx_;
    if (out_gen)
        *out_gen = ks->net_gen_;
    spin_unlock_irqrestore(&ks->lock__, f);
    return idx;
}
void sock__raise_sigpipe(void);
int sock__alloc_fd(struct krnl_socket *ks, int sock_type_flags, int *out_fd);
struct krnl_socket *sock__fetch_by_fd(int fd, struct vfs_node **out_node, int *out_err);
int sock__recv_core(struct vfs_node *node, u8 *kbuf, int count, int msg_flags, u32 *out_src_ip, u16 *out_src_port);
int sock__send_core(struct vfs_node *node, const u8 *kbuf, int count, int msg_flags, bool has_dest, u32 dest_ip, u16 dest_port);
int unix__buf_used__(const struct unix_buf *b);
void sock__rel_fd_batch(struct vfs_node **nodes, int count);
int unix__read(struct krnl_socket *ks, u8 *out_buf, int count, bool is_nonblock, bool is_peek, struct vfs_node **out_nodes, int max_nodes, int *out_count, bool *out_ctrunc);
int unix__write(struct krnl_socket *ks, const u8 *buf, int count, bool is_nonblock, bool is_nosig, struct vfs_node **pass_nodes, int num_fds);
void unix__close(struct krnl_socket *ks);
int unix__poll_events(struct krnl_socket *ks, i16 requested_events);
int unix__shutdown(struct krnl_socket *ks, int how);
int unix__bind(struct krnl_socket *ks, const char *sun_path, usize path_len);
int unix__listen(struct krnl_socket *ks, int backlog);
int unix__accept(struct krnl_socket *ks, bool is_nonblock, struct krnl_socket **out_client);
int unix__connect(struct krnl_socket *ks, const char *sun_path, usize path_len, bool is_nonblock);

// end