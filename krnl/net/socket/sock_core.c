// sock_core.c
// last updated: 25/11/2026
#include "sock_internal.h"
#include "net/tcp.h"
#include "net/udp.h"
#include "net/net.h"
#include "mm/heap.h"
#include "dlib/string.h"
bool has_sock_signal(void)
{
    if (!cur_task)
        return false;
    return (cur_task->pending_signals_ & ~cur_task->blocked_signals_) != 0;
}
void sock__raise_sigpipe(void)
{
    if (!cur_task)
        return;
    task__send_sig(cur_task, 13);
}
int sock__recv_core(struct vfs_node *node, u8 *kbuf, int count, int msg_flags, u32 *out_src_ip, u16 *out_src_port)
{
    if (!node || !node->ptr_)
        return -err_badf;
    if (count <= 0)
        return 0;
    struct krnl_socket *ks = (struct krnl_socket *)node->ptr_;
    bool is_nonblock = (node->flags_ & O_NONBLOCK) || (msg_flags & KRNL_MSG_DONTWAIT);
    bool is_peek = (msg_flags & KRNL_MSG_PEEK) != 0;
    if (ks->domain_ == KRNL_AF_UNIX)
        return unix__read(ks, kbuf, count, is_nonblock, is_peek, 0, 0, 0);
    if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_STREAM)
    {
        if (ks->net_idx_ < 0)
            return -err_notconn;
        int chunk = count > 65535 ? 65535 : count;
        while (1)
        {
            int r = tcp__sock_recv_nb(ks->net_idx_, kbuf, (u16)chunk, is_peek);
            if (r >= 0 || r != -err_again)
            {
                if (r > 0 && (out_src_ip || out_src_port))
                {
                    u32 rip = 0;
                    u16 rport = 0;
                    if (tcp__sock_fetch_addr(ks->net_idx_, true, &rip, &rport) == 0)
                    {
                        if (out_src_ip)
                            *out_src_ip = rip;
                        if (out_src_port)
                            *out_src_port = rport;
                    }
                }
                return r;
            }
            if (is_nonblock)
                return -err_again;
            if (has_sock_signal())
                return -err_intr;
            task__sleep(1);
        }
    }
    if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_DGRAM)
    {
        irq_flags_t kflags;
        spin_lock_irqsave(&ks->lock__, &kflags);
        int net_idx = ks->net_idx_;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        if (net_idx < 0)
        {
            int b = udp__sock_bind(-1, 0);
            if (b < 0)
                return b;
            spin_lock_irqsave(&ks->lock__, &kflags);
            if (ks->net_idx_ < 0)
            {
                ks->net_idx_ = b;
                ks->is_bound_ = true;
                ks->local_port_ = udp__sock_fetch_port(b);
                net_idx = b;
                spin_unlock_irqrestore(&ks->lock__, kflags);
            }
            else
            {
                net_idx = ks->net_idx_;
                spin_unlock_irqrestore(&ks->lock__, kflags);
                udp__sock_close(b);
            }
        }
        int chunk = count > 1500 ? 1500 : count;
        while (1)
        {
            int r = udp__sock_recv_nb(net_idx, kbuf, (u16)chunk, out_src_ip, out_src_port, is_peek);
            if (r >= 0 || r != -err_again)
                return r;
            if (is_nonblock)
                return -err_again;
            if (has_sock_signal())
                return -err_intr;
            task__sleep(1);
        }
    }
    return -err_opnotsupp;
}
int sock__send_core(struct vfs_node *node, const u8 *kbuf, int count, int msg_flags, bool has_dest, u32 dest_ip, u16 dest_port)
{
    if (!node || !node->ptr_)
        return -err_badf;
    if (count < 0)
        return -err_inval;
    struct krnl_socket *ks = (struct krnl_socket *)node->ptr_;
    bool is_nonblock = (node->flags_ & O_NONBLOCK) || (msg_flags & KRNL_MSG_DONTWAIT);
    bool is_nosig = (msg_flags & KRNL_MSG_NOSIGNAL) != 0;
    if (ks->domain_ == KRNL_AF_UNIX)
        return unix__write(ks, kbuf, count, is_nonblock, is_nosig, 0, 0);
    if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_STREAM)
    {
        if (ks->net_idx_ < 0)
            return -err_notconn;
        int chunk = count > 65535 ? 65535 : count;
        while (1)
        {
            int r = tcp__sock_send_nb(ks->net_idx_, kbuf, (u16)chunk, is_nonblock);
            if (r == -err_pipe && !is_nosig)
                sock__raise_sigpipe();
            if (r != -err_again || is_nonblock)
                return r;
            if (has_sock_signal())
                return -err_intr;
            task__sleep(1);
        }
    }
    if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_DGRAM)
    {
        irq_flags_t kflags;
        spin_lock_irqsave(&ks->lock__, &kflags);
        u32 tip = has_dest ? dest_ip : ks->remote_ip_;
        u16 tport = has_dest ? dest_port : ks->remote_port_;
        bool is_conn = ks->is_connected_;
        int net_idx = ks->net_idx_;
        u16 lport = ks->local_port_;
        spin_unlock_irqrestore(&ks->lock__, kflags);
        if (!tip && tport == 0)
            return -err_destaddrreq;
        if (!has_dest && !is_conn)
            return -err_destaddrreq;
        if (net_idx < 0)
        {
            int b = udp__sock_bind(-1, 0);
            if (b < 0)
                return b;
            spin_lock_irqsave(&ks->lock__, &kflags);
            if (ks->net_idx_ < 0)
            {
                ks->net_idx_ = b;
                ks->is_bound_ = true;
                ks->local_port_ = udp__sock_fetch_port(b);
                lport = ks->local_port_;
                spin_unlock_irqrestore(&ks->lock__, kflags);
            }
            else
            {
                lport = ks->local_port_;
                spin_unlock_irqrestore(&ks->lock__, kflags);
                udp__sock_close(b);
            }
        }
        if (count > 1472)
            return -err_msgsize;
        return (int)udp__sys_send(tip, tport, lport, kbuf, (u16)count);
    }
    return -err_opnotsupp;
}
static int sock_vfs_read(struct vfs_node *node, u64 offset, u32 size, u8 *buf)
{
    (void)offset;
    return sock__recv_core(node, buf, (int)size, 0, 0, 0);
}
static int sock_vfs_write(struct vfs_node *node, u64 offset, u32 size, const u8 *buf)
{
    (void)offset;
    return sock__send_core(node, buf, (int)size, 0, false, 0, 0);
}
static void sock_vfs_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct krnl_socket *ks = (struct krnl_socket *)node->ptr_;
    if (ks->domain_ == KRNL_AF_UNIX && ks->unix_pair_)
        unix__close(ks);
    else if (ks->domain_ == KRNL_AF_INET)
    {
        if (ks->type_ == KRNL_SOCK_STREAM && ks->net_idx_ >= 0)
            tcp__sock_close(ks->net_idx_);
        else if (ks->type_ == KRNL_SOCK_DGRAM && ks->net_idx_ >= 0)
            udp__sock_close(ks->net_idx_);
    }
    mfree_kern(ks);
    node->ptr_ = 0;
}
static int sock_vfs_ioctl(struct vfs_node *node, u64 req, void *arg)
{
    if (!node || !node->ptr_)
        return -err_badf;
    struct krnl_socket *ks = (struct krnl_socket *)node->ptr_;
    if (req == 0x5421ULL)
    {
        int on = arg ? *(const int *)arg : 0;
        if (on)
            node->flags_ |= O_NONBLOCK;
        else
            node->flags_ &= (u32)~O_NONBLOCK;
        return 0;
    }
    if (req == 0x541BULL && arg)
    {
        int bytes = 0;
        if (ks->domain_ == KRNL_AF_UNIX && ks->unix_pair_)
        {
            struct unix_pair *pair = ks->unix_pair_;
            irq_flags_t flags;
            spin_lock_irqsave(&pair->lock__, &flags);
            bytes = unix__buf_used__(&pair->end_[ks->unix_side_]);
            spin_unlock_irqrestore(&pair->lock__, flags);
        }
        else if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_STREAM && ks->net_idx_ >= 0)
            bytes = tcp__sock_rx_avail(ks->net_idx_);
        else if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_DGRAM && ks->net_idx_ >= 0)
            bytes = udp__sock_rx_avail(ks->net_idx_);
        *(int *)arg = bytes;
        return 0;
    }
    return -err_notty;
}
int sock__alloc_fd(struct krnl_socket *ks, int sock_type_flags, int *out_fd)
{
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return -err_nomem;
    memset(node, 0, sizeof(struct vfs_node));
    node->flags_ = O_RDWR | ((sock_type_flags & KRNL_SOCK_NONBLOCK) ? O_NONBLOCK : 0);
    node->mode_ = 0140600U;
    node->uid_ = cur_task ? (u32)cur_task->euid_ : 0;
    node->gid_ = cur_task ? (u32)cur_task->egid_ : 0;
    node->read_ = sock_vfs_read;
    node->write_ = sock_vfs_write;
    node->close_ = sock_vfs_close;
    node->ioctl_ = sock_vfs_ioctl;
    node->is_socket_ = true;
    node->refcount_ = 1;
    node->ptr_ = ks;
    int fd = vfs__alloc_fd(node);
    if (fd < 0)
    {
        mfree_kern(node);
        return fd;
    }
    if ((sock_type_flags & KRNL_SOCK_CLOEXEC) && cur_task)
        cur_task->fd_flags_[fd] |= FD_CLOEXEC;
    *out_fd = fd;
    return 0;
}
struct krnl_socket *sock__fetch_by_fd(int fd, struct vfs_node **out_node)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return 0;
    if (!node->is_socket_ || !node->ptr_)
    {
        vfs__rel_node(node);
        return 0;
    }
    if (!out_node)
    {
        vfs__rel_node(node);
        return 0;
    }
    *out_node = node;
    return (struct krnl_socket *)node->ptr_;
}
int sock__poll_events(struct vfs_node *node, i16 requested_events)
{
    if (!node || !node->is_socket_ || !node->ptr_)
        return POLLNVAL_BIT;
    struct krnl_socket *ks = (struct krnl_socket *)node->ptr_;
    int rev = 0;
    if (ks->domain_ == KRNL_AF_UNIX && ks->unix_pair_)
        return unix__poll_events(ks, requested_events);
    if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_STREAM)
    {
        if (ks->net_idx_ < 0)
            return (requested_events & POLLOUT_BIT) ? POLLOUT_BIT : 0;
        int st = tcp__sock_poll_state(ks->net_idx_);
        if (st & (POLLIN_BIT | POLLERR_BIT | POLLHUP_BIT))
        {
            if ((st & POLLIN_BIT) && (requested_events & POLLIN_BIT))
                rev |= POLLIN_BIT;
            rev |= (st & (POLLERR_BIT | POLLHUP_BIT));
        }
        if ((st & POLLOUT_BIT) && (requested_events & POLLOUT_BIT))
            rev |= POLLOUT_BIT;
        return rev;
    }
    if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_DGRAM)
    {
        int st = (ks->net_idx_ >= 0) ? udp__sock_poll_state(ks->net_idx_) : POLLOUT_BIT;
        if ((st & POLLIN_BIT) && (requested_events & POLLIN_BIT))
            rev |= POLLIN_BIT;
        if ((st & POLLOUT_BIT) && (requested_events & POLLOUT_BIT))
            rev |= POLLOUT_BIT;
        return rev;
    }
    return 0;
}
u64 sys_socket_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int domain = (int)arg1;
    int raw_type = (int)arg2;
    int protocol = (int)arg3;
    int base_type = raw_type & 0xF;
    if (domain != KRNL_AF_INET && domain != KRNL_AF_UNIX)
        return (u64)-err_afnosupport;
    if (base_type != KRNL_SOCK_STREAM && base_type != KRNL_SOCK_DGRAM)
        return (u64)-err_socktnosupport;
    if (domain == KRNL_AF_UNIX && base_type != KRNL_SOCK_STREAM)
        return (u64)-err_socktnosupport;
    struct krnl_socket *ks = (struct krnl_socket *)malloc_kern(sizeof(struct krnl_socket));
    if (!ks)
        return (u64)-err_nomem;
    memset(ks, 0, sizeof(struct krnl_socket));
    ks->domain_ = domain;
    ks->type_ = base_type;
    ks->protocol_ = protocol;
    ks->net_idx_ = -1;
    if (domain == KRNL_AF_UNIX)
    {
        struct unix_pair *pair = (struct unix_pair *)malloc_kern(sizeof(struct unix_pair));
        if (!pair)
        {
            mfree_kern(ks);
            return (u64)-err_nomem;
        }
        memset(pair, 0, sizeof(struct unix_pair));
        wq__init(&pair->wq_);
        pair->open_mask_ = 1;
        if (cur_task)
        {
            pair->cred_[0].pid_ = cur_task->pid_;
            pair->cred_[0].uid_ = (u32)cur_task->euid_;
            pair->cred_[0].gid_ = (u32)cur_task->egid_;
            pair->cred_[1] = pair->cred_[0];
        }
        ks->unix_pair_ = pair;
        ks->unix_side_ = 0;
    }
    int fd = -1;
    int rc = sock__alloc_fd(ks, raw_type, &fd);
    if (rc < 0)
    {
        if (ks->unix_pair_)
            mfree_kern(ks->unix_pair_);
        mfree_kern(ks);
        return (u64)rc;
    }
    return (u64)fd;
}
u64 sys_sendmsg_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_sendmsg_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    struct vfs_node *sock_node = vfs__get_fd(kargs.fd_);
    if (!sock_node || !sock_node->is_socket_)
    {
        if (sock_node)
            vfs__rel_node(sock_node);
        return (u64)-err_notsock;
    }
    struct krnl_socket *ks = (struct krnl_socket *)sock_node->ptr_;
    if (!ks)
    {
        vfs__rel_node(sock_node);
        return (u64)-err_notsock;
    }
    if (kargs.num_fds_ < 0 || kargs.num_fds_ > UNIX_MAX_PASS_FDS)
    {
        vfs__rel_node(sock_node);
        return (u64)-err_inval;
    }
    if (kargs.num_fds_ > 0 && ks->domain_ != KRNL_AF_UNIX)
    {
        vfs__rel_node(sock_node);
        return (u64)-err_opnotsupp;
    }
    struct vfs_node *pass_nodes[UNIX_MAX_PASS_FDS];
    memset(pass_nodes, 0, sizeof(pass_nodes));
    int retained_cnt = 0;
    if (kargs.num_fds_ > 0)
    {
        if (!kargs.pass_fds_)
        {
            vfs__rel_node(sock_node);
            return (u64)-err_fault;
        }
        int user_fds[UNIX_MAX_PASS_FDS];
        if (uaccess__from_user(user_fds, kargs.pass_fds_, (u64)kargs.num_fds_ * sizeof(int)) != 0)
        {
            vfs__rel_node(sock_node);
            return (u64)-err_fault;
        }
        for (int i = 0; i < kargs.num_fds_; i++)
        {
            pass_nodes[i] = vfs__get_fd(user_fds[i]);
            if (!pass_nodes[i])
            {
                for (int r = 0; r < retained_cnt; r++)
                    vfs__rel_node(pass_nodes[r]);
                vfs__rel_node(sock_node);
                return (u64)-err_badf;
            }
            retained_cnt++;
        }
    }
    if (kargs.len_ > 65535ULL)
        kargs.len_ = 65535ULL;
    if (kargs.len_ > 0 && !is_user_ptr_valid(kargs.buf_, kargs.len_))
    {
        for (int r = 0; r < retained_cnt; r++)
            vfs__rel_node(pass_nodes[r]);
        vfs__rel_node(sock_node);
        return (u64)-err_fault;
    }
    u8 *kbuf = 0;
    if (kargs.len_ > 0)
    {
        kbuf = (u8 *)malloc_kern(kargs.len_);
        if (!kbuf)
        {
            for (int r = 0; r < retained_cnt; r++)
                vfs__rel_node(pass_nodes[r]);
            vfs__rel_node(sock_node);
            return (u64)-err_nomem;
        }
        if (uaccess__from_user(kbuf, kargs.buf_, kargs.len_) != 0)
        {
            mfree_kern(kbuf);
            for (int r = 0; r < retained_cnt; r++)
                vfs__rel_node(pass_nodes[r]);
            vfs__rel_node(sock_node);
            return (u64)-err_fault;
        }
    }
    int res;
    if (ks->domain_ == KRNL_AF_UNIX)
    {
        bool is_nonblock = (sock_node->flags_ & O_NONBLOCK) || (kargs.flags_ & KRNL_MSG_DONTWAIT);
        bool is_nosig = (kargs.flags_ & KRNL_MSG_NOSIGNAL) != 0;
        res = unix__write(ks, kbuf ? kbuf : (const u8 *)"", (int)kargs.len_, is_nonblock, is_nosig, pass_nodes, kargs.num_fds_);
    }
    else
        res = sock__send_core(sock_node, kbuf ? kbuf : (const u8 *)"", (int)kargs.len_, kargs.flags_, false, 0, 0);
    if (kbuf)
        mfree_kern(kbuf);
    for (int r = 0; r < retained_cnt; r++)
        vfs__rel_node(pass_nodes[r]);
    vfs__rel_node(sock_node);
    return (u64)res;
}
u64 sys_recvmsg_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_recvmsg_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    struct vfs_node *snode = 0;
    struct krnl_socket *ks = sock__fetch_by_fd(kargs.fd_, &snode);
    if (!ks || !snode)
        return (u64)-err_notsock;
    int max_fds = kargs.max_fds_;
    if (max_fds < 0)
    {
        vfs__rel_node(snode);
        return (u64)-err_inval;
    }
    if (max_fds > UNIX_MAX_PASS_FDS)
        max_fds = UNIX_MAX_PASS_FDS;
    if (kargs.len_ == 0)
    {
        vfs__rel_node(snode);
        return 0;
    }
    if (kargs.len_ > 65535ULL)
        kargs.len_ = 65535ULL;
    if (!kargs.buf_)
    {
        vfs__rel_node(snode);
        return (u64)-err_fault;
    }
    if (max_fds > 0 && (!kargs.recv_fds_ || !kargs.num_fds_out_))
    {
        vfs__rel_node(snode);
        return (u64)-err_fault;
    }
    u8 *kbuf = (u8 *)malloc_kern(kargs.len_);
    if (!kbuf)
    {
        vfs__rel_node(snode);
        return (u64)-err_nomem;
    }
    struct vfs_node *got_nodes[UNIX_MAX_PASS_FDS];
    memset(got_nodes, 0, sizeof(got_nodes));
    int got_cnt = 0;
    int res;
    if (ks->domain_ == KRNL_AF_UNIX)
    {
        bool is_nonblock = (snode->flags_ & O_NONBLOCK) || (kargs.flags_ & KRNL_MSG_DONTWAIT);
        bool is_peek = (kargs.flags_ & KRNL_MSG_PEEK) != 0;
        res = unix__read(ks, kbuf, (int)kargs.len_, is_nonblock, is_peek, got_nodes, max_fds, &got_cnt);
    }
    else
        res = sock__recv_core(snode, kbuf, (int)kargs.len_, kargs.flags_, 0, 0);
    vfs__rel_node(snode);
    if (res > 0 && uaccess__to_user(kargs.buf_, kbuf, (u64)res) != 0)
    {
        mfree_kern(kbuf);
        sock__rel_fd_batch(got_nodes, got_cnt);
        return (u64)-err_fault;
    }
    mfree_kern(kbuf);
    if (kargs.num_fds_out_)
    {
        int out_fds[UNIX_MAX_PASS_FDS];
        int installed = 0;
        bool has_fault = false;
        for (int i = 0; i < got_cnt; i++)
        {
            int new_fd = vfs__alloc_fd(got_nodes[i]);
            if (new_fd < 0)
            {
                sock__rel_fd_batch(&got_nodes[i], got_cnt - i);
                break;
            }
            out_fds[installed++] = new_fd;
        }
        if (installed > 0 && uaccess__to_user(kargs.recv_fds_, out_fds, (u64)installed * sizeof(int)) != 0)
            has_fault = true;
        if (!has_fault && uaccess__to_user(kargs.num_fds_out_, &installed, sizeof(int)) != 0)
            has_fault = true;
        if (has_fault)
        {
            for (int i = 0; i < installed; i++)
                vfs__close(out_fds[i]);
            return (u64)-err_fault;
        }
    }
    else if (got_cnt > 0)
        sock__rel_fd_batch(got_nodes, got_cnt);
    return (u64)res;
}
u64 sys_shutdown_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int fd = (int)arg1;
    int how = (int)arg2;
    if (how < 0 || how > 2)
        return (u64)-err_inval;
    struct vfs_node *node = 0;
    struct krnl_socket *ks = sock__fetch_by_fd(fd, &node);
    if (!ks || !node)
        return (u64)-err_notsock;
    u64 rc = 0;
    if (ks->domain_ == KRNL_AF_UNIX && ks->unix_pair_)
        rc = (u64)unix__shutdown(ks, how);
    else if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_STREAM && ks->net_idx_ >= 0)
        rc = (u64)tcp__sock_shutdown(ks->net_idx_, how);
    vfs__rel_node(node);
    return rc;
}
u64 sys_setsockopt_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_sockopt_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    struct vfs_node *node = 0;
    struct krnl_socket *ks = sock__fetch_by_fd(kargs.fd_, &node);
    if (!ks || !node)
        return (u64)-err_notsock;
    int val = 0;
    if (kargs.optval_ && kargs.optlen_ >= sizeof(int))
    {
        if (uaccess__from_user(&val, kargs.optval_, sizeof(int)) != 0)
        {
            vfs__rel_node(node);
            return (u64)-err_fault;
        }
    }
    if (kargs.level_ == KRNL_SOL_SOCKET)
    {
        if (kargs.optname_ == KRNL_SO_REUSEADDR || kargs.optname_ == KRNL_SO_REUSEPORT)
            ks->is_reuseaddr_ = (val != 0);
        else if (kargs.optname_ == KRNL_SO_KEEPALIVE)
            ks->is_keepalive_ = (val != 0);
    }
    else if (kargs.level_ == KRNL_IPPROTO_TCP && kargs.optname_ == KRNL_TCP_NODELAY)
    {
        ks->is_nodelay_ = (val != 0);
    }
    vfs__rel_node(node);
    return 0;
}
u64 sys_getsockopt_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_sockopt_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    struct vfs_node *node = 0;
    struct krnl_socket *ks = sock__fetch_by_fd(kargs.fd_, &node);
    if (!ks || !node)
        return (u64)-err_notsock;
    if (!kargs.optval_ || !kargs.optlen_ptr_)
    {
        vfs__rel_node(node);
        return (u64)-err_fault;
    }
    u32 ulen = 0;
    if (uaccess__from_user(&ulen, kargs.optlen_ptr_, sizeof(u32)) != 0)
    {
        vfs__rel_node(node);
        return (u64)-err_fault;
    }
    int val = 0;
    if (kargs.level_ == KRNL_SOL_SOCKET)
    {
        if (kargs.optname_ == KRNL_SO_PEERCRED)
        {
            if (ks->domain_ != KRNL_AF_UNIX || !ks->unix_pair_)
            {
                vfs__rel_node(node);
                return (u64)-err_opnotsupp;
            }
            if (ulen < sizeof(struct krnl_ucred))
            {
                vfs__rel_node(node);
                return (u64)-err_inval;
            }
            struct unix_pair *pair = ks->unix_pair_;
            irq_flags_t pflags;
            spin_lock_irqsave(&pair->lock__, &pflags);
            struct krnl_ucred uc = pair->cred_[1 - ks->unix_side_];
            spin_unlock_irqrestore(&pair->lock__, pflags);
            vfs__rel_node(node);
            if (uaccess__to_user(kargs.optval_, &uc, sizeof(uc)) != 0)
                return (u64)-err_fault;
            u32 outl = (u32)sizeof(uc);
            uaccess__to_user(kargs.optlen_ptr_, &outl, sizeof(u32));
            return 0;
        }
        switch (kargs.optname_)
        {
        case KRNL_SO_TYPE:
            val = ks->type_;
            break;
        case KRNL_SO_REUSEADDR:
            val = ks->is_reuseaddr_ ? 1 : 0;
            break;
        case KRNL_SO_KEEPALIVE:
            val = ks->is_keepalive_ ? 1 : 0;
            break;
        case KRNL_SO_SNDBUF:
        case KRNL_SO_RCVBUF:
            val = 16384;
            break;
        case KRNL_SO_ERROR:
            if (ks->domain_ == KRNL_AF_INET && ks->type_ == KRNL_SOCK_STREAM && ks->net_idx_ >= 0)
            {
                net__poll();
                val = tcp__sock_fetch_so_error(ks->net_idx_, true);
            }
            else
            {
                val = ks->last_error_;
                ks->last_error_ = 0;
            }
            break;
        default:
            val = 0;
            break;
        }
    }
    else if (kargs.level_ == KRNL_IPPROTO_TCP && kargs.optname_ == KRNL_TCP_NODELAY)
        val = ks->is_nodelay_ ? 1 : 0;
    vfs__rel_node(node);
    if (ulen >= sizeof(int))
    {
        if (uaccess__to_user(kargs.optval_, &val, sizeof(int)) != 0)
            return (u64)-err_fault;
        u32 outl = sizeof(int);
        uaccess__to_user(kargs.optlen_ptr_, &outl, sizeof(u32));
    }
    return 0;
}
static u64 sock_addr_query(int fd, void *user_addr, u32 *user_len, bool is_peer)
{
    struct vfs_node *node = 0;
    struct krnl_socket *ks = sock__fetch_by_fd(fd, &node);
    if (!ks || !node)
        return (u64)-err_notsock;
    if (!user_addr || !user_len)
    {
        vfs__rel_node(node);
        return (u64)-err_fault;
    }
    u32 ulen = 0;
    if (uaccess__from_user(&ulen, user_len, sizeof(u32)) != 0)
    {
        vfs__rel_node(node);
        return (u64)-err_fault;
    }
    if (ks->domain_ == KRNL_AF_UNIX)
    {
        vfs__rel_node(node);
        u16 fam = KRNL_AF_UNIX;
        u32 to_copy = ulen < 2 ? ulen : 2;
        if (to_copy > 0 && uaccess__to_user(user_addr, &fam, to_copy) != 0)
            return (u64)-err_fault;
        u32 outl = 2;
        uaccess__to_user(user_len, &outl, sizeof(u32));
        return 0;
    }
    u32 ip = 0;
    u16 port = 0;
    if (ks->type_ == KRNL_SOCK_STREAM && ks->net_idx_ >= 0)
    {
        int r = tcp__sock_fetch_addr(ks->net_idx_, is_peer, &ip, &port);
        if (r < 0)
        {
            vfs__rel_node(node);
            return (u64)r;
        }
    }
    else if (is_peer)
    {
        if (!ks->is_connected_)
        {
            vfs__rel_node(node);
            return (u64)-err_notconn;
        }
        ip = ks->remote_ip_;
        port = ks->remote_port_;
    }
    else
    {
        ip = ks->is_bound_ ? ks->local_ip_ : net__fetch_ip();
        port = ks->local_port_;
    }
    vfs__rel_node(node);
    struct krnl_sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family_ = KRNL_AF_INET;
    sin.sin_port_ = net__htons(port);
    sin.sin_addr_ = ip;
    u32 to_copy = ulen < sizeof(sin) ? ulen : (u32)sizeof(sin);
    if (to_copy > 0 && uaccess__to_user(user_addr, &sin, to_copy) != 0)
        return (u64)-err_fault;
    u32 outl = (u32)sizeof(sin);
    uaccess__to_user(user_len, &outl, sizeof(u32));
    return 0;
}
u64 sys_getsockname_handler(u64 arg1, u64 arg2, u64 arg3)
{
    return sock_addr_query((int)arg1, (void *)arg2, (u32 *)arg3, false);
}
u64 sys_getpeername_handler(u64 arg1, u64 arg2, u64 arg3)
{
    return sock_addr_query((int)arg1, (void *)arg2, (u32 *)arg3, true);
}

// end