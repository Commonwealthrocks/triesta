// sock_unix.c
// last updated: 17/11/2026
#include "sock_internal.h"
#include "mm/heap.h"
#include "dlib/string.h"
// locked: caller must hold pair->lock__ ->
int unix__buf_used__(const struct unix_buf *b)
{
    int u = b->tail_ - b->head_;
    if (u < 0)
        u += UNIX_SOCK_BUF_SIZE;
    return u;
}
static int fetch_buf_free(const struct unix_buf *b)
{
    return (UNIX_SOCK_BUF_SIZE - 1) - unix__buf_used__(b);
}
static bool has_fd_queue_space(const struct unix_buf *b)
{
    return ((b->fd_tail_ + 1) % UNIX_MAX_FD_MSGS) != b->fd_head_;
}
void sock__rel_fd_batch(struct vfs_node **nodes, int count)
{
    for (int i = 0; i < count; i++)
    {
        if (nodes[i])
            vfs__rel_node(nodes[i]);
    }
}
int unix__read(struct krnl_socket *ks, u8 *out_buf, int count, bool is_nonblock, bool is_peek, struct vfs_node **out_nodes, int max_nodes, int *out_count)
{
    struct unix_pair *pair = ks->unix_pair_;
    if (!pair)
        return -err_badf;
    if (out_count)
        *out_count = 0;
    int side = ks->unix_side_;
    int other = 1 - side;
    struct vfs_node *discard[UNIX_MAX_PASS_FDS];
    int discard_cnt = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    while (1)
    {
        struct unix_buf *rb = &pair->end_[side];
        struct unix_buf *peer = &pair->end_[other];
        bool is_peer_closed = !(pair->open_mask_ & (1 << other));
        if (rb->is_shut_rd_)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return 0;
        }
        if (rb->head_ != rb->tail_)
        {
            int copied = 0;
            int pos = rb->head_;
            while (pos != rb->tail_ && copied < count)
            {
                out_buf[copied++] = rb->data_[pos];
                pos = (pos + 1) % UNIX_SOCK_BUF_SIZE;
            }
            if (!is_peek)
            {
                rb->head_ = pos;
                if (rb->fd_head_ != rb->fd_tail_)
                {
                    struct unix_fd_msg *m = &rb->fd_msgs_[rb->fd_head_];
                    int keep = 0;
                    for (int i = 0; i < m->count_; i++)
                    {
                        if (out_nodes && keep < max_nodes)
                            out_nodes[keep++] = m->nodes_[i];
                        else if (discard_cnt < UNIX_MAX_PASS_FDS)
                            discard[discard_cnt++] = m->nodes_[i];
                        m->nodes_[i] = 0;
                    }
                    m->count_ = 0;
                    rb->fd_head_ = (rb->fd_head_ + 1) % UNIX_MAX_FD_MSGS;
                    if (out_count)
                        *out_count = keep;
                }
                wq__wake_all(&pair->wq_);
            }
            spin_unlock_irqrestore(&pair->lock__, flags);
            sock__rel_fd_batch(discard, discard_cnt);
            return copied;
        }
        if (is_peer_closed || peer->is_shut_wr_)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return 0;
        }
        if (is_nonblock)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return -err_again;
        }
        if (has_sock_signal())
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&pair->wq_, &pair->lock__, &flags);
    }
}
int unix__write(struct krnl_socket *ks, const u8 *buf, int count, bool is_nonblock, bool is_nosig, struct vfs_node **pass_nodes, int num_fds)
{
    struct unix_pair *pair = ks->unix_pair_;
    if (!pair)
        return -err_badf;
    if (count == 0 && num_fds == 0)
        return 0;
    if (num_fds > 0 && count == 0)
        return -err_inval;
    for (int i = 0; i < num_fds; i++)
    {
        if (pass_nodes[i] && pass_nodes[i]->is_socket_ && pass_nodes[i]->ptr_)
        {
            struct krnl_socket *pks = (struct krnl_socket *)pass_nodes[i]->ptr_;
            if (pks->domain_ == KRNL_AF_UNIX && pks->unix_pair_ == pair)
                return -err_inval;
        }
    }
    int side = ks->unix_side_;
    int other = 1 - side;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    while (1)
    {
        struct unix_buf *sb = &pair->end_[side];
        struct unix_buf *peer_rx = &pair->end_[other];
        bool is_peer_closed = !(pair->open_mask_ & (1 << other));
        if (sb->is_shut_wr_ || is_peer_closed || peer_rx->is_shut_rd_)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            if (!is_nosig)
                sock__raise_sigpipe();
            return -err_pipe;
        }
        int free_sp = fetch_buf_free(peer_rx);
        bool is_fd_ok = (num_fds == 0) || has_fd_queue_space(peer_rx);
        if (free_sp > 0 && is_fd_ok)
        {
            int n = count < free_sp ? count : free_sp;
            for (int i = 0; i < n; i++)
            {
                peer_rx->data_[peer_rx->tail_] = buf[i];
                peer_rx->tail_ = (peer_rx->tail_ + 1) % UNIX_SOCK_BUF_SIZE;
            }
            if (num_fds > 0)
            {
                struct unix_fd_msg *m = &peer_rx->fd_msgs_[peer_rx->fd_tail_];
                m->count_ = num_fds;
                for (int i = 0; i < num_fds; i++)
                {
                    __sync_add_and_fetch(&pass_nodes[i]->refcount_, 1);
                    m->nodes_[i] = pass_nodes[i];
                }
                peer_rx->fd_tail_ = (peer_rx->fd_tail_ + 1) % UNIX_MAX_FD_MSGS;
            }
            wq__wake_all(&pair->wq_);
            spin_unlock_irqrestore(&pair->lock__, flags);
            return n;
        }
        if (is_nonblock)
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return -err_again;
        }
        if (has_sock_signal())
        {
            spin_unlock_irqrestore(&pair->lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&pair->wq_, &pair->lock__, &flags);
    }
}
void unix__close(struct krnl_socket *ks)
{
    struct unix_pair *pair = ks->unix_pair_;
    if (!pair)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    pair->open_mask_ &= ~(1 << ks->unix_side_);
    wq__wake_all(&pair->wq_);
    bool should_free_pair = (pair->open_mask_ == 0);
    spin_unlock_irqrestore(&pair->lock__, flags);
    if (should_free_pair)
    {
        for (int e = 0; e < 2; e++)
        {
            struct unix_buf *ub = &pair->end_[e];
            while (ub->fd_head_ != ub->fd_tail_)
            {
                struct unix_fd_msg *m = &ub->fd_msgs_[ub->fd_head_];
                sock__rel_fd_batch(m->nodes_, m->count_);
                ub->fd_head_ = (ub->fd_head_ + 1) % UNIX_MAX_FD_MSGS;
            }
        }
        mfree_kern(pair);
    }
}
int unix__poll_events(struct krnl_socket *ks, i16 requested_events)
{
    struct unix_pair *pair = ks->unix_pair_;
    if (!pair)
        return 0;
    int side = ks->unix_side_;
    int other = 1 - side;
    int rev = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    struct unix_buf *rb = &pair->end_[side];
    struct unix_buf *sb = &pair->end_[side];
    struct unix_buf *peer = &pair->end_[other];
    bool is_peer_closed = !(pair->open_mask_ & (1 << other));
    bool has_data = (rb->head_ != rb->tail_);
    bool has_space = (fetch_buf_free(peer) > 0);
    if (has_data || is_peer_closed || peer->is_shut_wr_ || rb->is_shut_rd_)
    {
        if (requested_events & POLLIN_BIT)
            rev |= POLLIN_BIT;
    }
    if (!is_peer_closed && !sb->is_shut_wr_ && !peer->is_shut_rd_ && has_space)
    {
        if (requested_events & POLLOUT_BIT)
            rev |= POLLOUT_BIT;
    }
    if (is_peer_closed || peer->is_shut_wr_)
        rev |= POLLHUP_BIT;
    spin_unlock_irqrestore(&pair->lock__, flags);
    return rev;
}
int unix__shutdown(struct krnl_socket *ks, int how)
{
    struct unix_pair *pair = ks->unix_pair_;
    if (!pair)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pair->lock__, &flags);
    if (how == KRNL_SHUT_RD || how == KRNL_SHUT_RDWR)
        pair->end_[ks->unix_side_].is_shut_rd_ = true;
    if (how == KRNL_SHUT_WR || how == KRNL_SHUT_RDWR)
        pair->end_[ks->unix_side_].is_shut_wr_ = true;
    wq__wake_all(&pair->wq_);
    spin_unlock_irqrestore(&pair->lock__, flags);
    return 0;
}
u64 sys_socketpair_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_socketpair_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (!kargs.sv_)
        return (u64)-err_fault;
    int base_type = kargs.type_ & 0xF;
    if (kargs.domain_ != KRNL_AF_UNIX)
        return (u64)-err_afnosupport;
    if (base_type != KRNL_SOCK_STREAM && base_type != KRNL_SOCK_DGRAM)
        return (u64)-err_socktnosupport;
    struct unix_pair *pair = (struct unix_pair *)malloc_kern(sizeof(struct unix_pair));
    if (!pair)
        return (u64)-err_nomem;
    memset(pair, 0, sizeof(struct unix_pair));
    wq__init(&pair->wq_);
    pair->open_mask_ = 0x3;
    if (cur_task)
    {
        for (int i = 0; i < 2; i++)
        {
            pair->cred_[i].pid_ = cur_task->pid_;
            pair->cred_[i].uid_ = (u32)cur_task->euid_;
            pair->cred_[i].gid_ = (u32)cur_task->egid_;
        }
    }
    struct krnl_socket *ks0 = (struct krnl_socket *)malloc_kern(sizeof(struct krnl_socket));
    struct krnl_socket *ks1 = (struct krnl_socket *)malloc_kern(sizeof(struct krnl_socket));
    if (!ks0 || !ks1)
    {
        if (ks0)
            mfree_kern(ks0);
        if (ks1)
            mfree_kern(ks1);
        mfree_kern(pair);
        return (u64)-err_nomem;
    }
    memset(ks0, 0, sizeof(struct krnl_socket));
    memset(ks1, 0, sizeof(struct krnl_socket));
    ks0->domain_ = ks1->domain_ = KRNL_AF_UNIX;
    ks0->type_ = ks1->type_ = KRNL_SOCK_STREAM;
    ks0->net_idx_ = ks1->net_idx_ = -1;
    ks0->unix_pair_ = ks1->unix_pair_ = pair;
    ks0->unix_side_ = 0;
    ks1->unix_side_ = 1;
    int sv[2] = { -1, -1 };
    int r0 = sock__alloc_fd(ks0, kargs.type_, &sv[0]);
    if (r0 < 0)
    {
        mfree_kern(ks0);
        mfree_kern(ks1);
        mfree_kern(pair);
        return (u64)r0;
    }
    int r1 = sock__alloc_fd(ks1, kargs.type_, &sv[1]);
    if (r1 < 0)
    {
        vfs__close(sv[0]);
        mfree_kern(ks1);
        return (u64)r1;
    }
    if (uaccess__to_user(kargs.sv_, sv, sizeof(sv)) != 0)
    {
        vfs__close(sv[0]);
        vfs__close(sv[1]);
        return (u64)-err_fault;
    }
    return 0;
}

// end