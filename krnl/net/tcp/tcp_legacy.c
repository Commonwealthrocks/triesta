// tcp_legacy.c
// last updated: 13/12/2026
#include "tcp_internal.h"
#include "dlib/string.h"
i64 tcp__sys_connect(u32 dest_ip, u16 dest_port)
{
    if (!tcp_sockets__)
        return -err_perm;
    struct task *t = cur_task;
    u32 caller_uid = t ? (u32)t->euid_ : 0;
    irq_flags_t flags;
    net__lock(&flags);
    int sock_idx = -1;
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (!tcp_sockets__[i].is_in_use_)
        {
            sock_idx = i;
            break;
        }
    }
    if (sock_idx < 0)
    {
        net__unlock(flags);
        return -err_perm;
    }
    struct tcp_socket *sock = &tcp_sockets__[sock_idx];
    memset(sock, 0, sizeof(struct tcp_socket));
    sock->is_in_use_ = true;
    sock->gen_ = tcp_next_gen__++;
    sock->state_ = _tcp_syn_sent;
    sock->owner_uid_ = caller_uid;
    sock->local_ip_ = net__fetch_ip();
    sock->local_port_ = tcp__alloc_ephem_port__();
    sock->remote_ip_ = dest_ip;
    sock->remote_port_ = dest_port;
    sock->seq_num_ = tcp__mk_isn();
    sock->ack_num_ = 0;
    sock->rx_head_ = 0;
    sock->rx_tail_ = 0;
    sock->tx_head_ = 0;
    sock->tx_tail_ = 0;
    sock->tx_nxt_ = 0;
    sock->tx_nxt_seq_ = sock->seq_num_;
    sock->retransmits_ = 0;
    sock->last_tx_time_ = 0;
    sock->remote_window_ = 1460;
    sock->parent_listener_ = -1;
    sock->is_accepted_ = false;
    tcp__send_seg(sock, TCP_SYN, 0, 0);
    sock->last_tx_time_ = timer_ticks__;
    net__unlock(flags);
    return sock_idx;
}
i64 tcp__sys_listen(u16 port)
{
    if (!tcp_sockets__ || port == 0)
        return -err_perm;
    struct task *t = cur_task;
    if (port < 1024 && t && t->is_ring3_ && t->euid_ != 0)
        return -err_acces;
    u32 caller_uid = t ? (u32)t->euid_ : 0;
    irq_flags_t flags;
    net__lock(&flags);
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (tcp_sockets__[i].is_in_use_ && tcp_sockets__[i].local_port_ == port && tcp_sockets__[i].state_ == _tcp_listen)
        {
            if (!is_tcp_owner(&tcp_sockets__[i]))
            {
                net__unlock(flags);
                return -err_acces;
            }
            net__unlock(flags);
            return i;
        }
    }
    int sock_idx = -1;
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (!tcp_sockets__[i].is_in_use_)
        {
            sock_idx = i;
            break;
        }
    }
    if (sock_idx < 0)
    {
        net__unlock(flags);
        return -err_perm;
    }
    struct tcp_socket *sock = &tcp_sockets__[sock_idx];
    memset(sock, 0, sizeof(struct tcp_socket));
    sock->is_in_use_ = true;
    sock->gen_ = tcp_next_gen__++;
    sock->state_ = _tcp_listen;
    sock->owner_uid_ = caller_uid;
    sock->local_ip_ = net__fetch_ip();
    sock->local_port_ = port;
    sock->parent_listener_ = -1;
    sock->is_accepted_ = false;
    net__unlock(flags);
    return sock_idx;
}
i64 tcp__sys_accept(i64 listen_sock, u32 *out_client_ip, u16 *out_client_port)
{
    if (!tcp_sockets__ || listen_sock < 0 || listen_sock >= MAX_TCP_SOCKETS)
        return -err_perm;
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[listen_sock].is_in_use_ || tcp_sockets__[listen_sock].state_ != _tcp_listen)
    {
        net__unlock(flags);
        return -err_perm;
    }
    if (!is_tcp_owner(&tcp_sockets__[listen_sock]))
    {
        net__unlock(flags);
        return -err_acces;
    }
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (tcp_sockets__[i].is_in_use_ && tcp_sockets__[i].parent_listener_ == listen_sock &&
            (tcp_sockets__[i].state_ == _tcp_established || tcp_sockets__[i].state_ == _tcp_close_wait) &&
            !tcp_sockets__[i].is_accepted_)
        {
            tcp_sockets__[i].is_accepted_ = true;
            if (out_client_ip)
                *out_client_ip = tcp_sockets__[i].remote_ip_;
            if (out_client_port)
                *out_client_port = tcp_sockets__[i].remote_port_;
            net__unlock(flags);
            return i;
        }
    }
    net__unlock(flags);
    return -err_noent;
}
i64 tcp__sys_send(i64 sock_idx, const void *data, u16 len)
{
    if (!tcp_sockets__ || sock_idx < 0 || sock_idx >= MAX_TCP_SOCKETS)
        return -err_perm;
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[sock_idx].is_in_use_)
    {
        net__unlock(flags);
        return -err_perm;
    }
    struct tcp_socket *sock = &tcp_sockets__[sock_idx];
    if (!is_tcp_owner(sock))
    {
        net__unlock(flags);
        return -err_acces;
    }
    if (sock->state_ != _tcp_established)
    {
        net__unlock(flags);
        return -err_perm;
    }
    const u8 *src = (const u8 *)data;
    u32 gen = sock->gen_;
    int copied = 0;
    while (copied < len)
    {
        if (!sock->is_in_use_ || sock->gen_ != gen || !is_tcp_owner(sock) || sock->state_ != _tcp_established)
        {
            net__unlock(flags);
            return copied > 0 ? copied : -err_perm;
        }
        int next_tail = (sock->tx_tail_ + 1) % TCP_TX_BUF_SIZE;
        if (next_tail == sock->tx_head_)
        {
            net__unlock(flags);
            net__poll();
            if (cur_task && task__pending_unblocked(cur_task))
                return copied > 0 ? copied : -err_intr;
            task__yield();
            net__lock(&flags);
            continue;
        }
        sock->tx_buf_[sock->tx_tail_] = src[copied++];
        sock->tx_tail_ = next_tail;
    }
    net__unlock(flags);
    return len;
}
i64 tcp__sys_recv(i64 sock_idx, void *out_buf, u16 max_len)
{
    if (!tcp_sockets__ || sock_idx < 0 || sock_idx >= MAX_TCP_SOCKETS)
        return -err_perm;
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[sock_idx].is_in_use_)
    {
        net__unlock(flags);
        return -err_perm;
    }
    struct tcp_socket *sock = &tcp_sockets__[sock_idx];
    if (!is_tcp_owner(sock))
    {
        net__unlock(flags);
        return -err_acces;
    }
    if (sock->rx_head_ == sock->rx_tail_)
    {
        if (sock->state_ == _tcp_close_wait || sock->state_ == _tcp_closed)
        {
            net__unlock(flags);
            return 0;
        }
        net__unlock(flags);
        return -err_noent;
    }
    int copied = 0;
    u8 *dst = (u8 *)out_buf;
    while (sock->rx_head_ != sock->rx_tail_ && copied < max_len)
    {
        dst[copied++] = sock->rx_buf_[sock->rx_head_];
        sock->rx_head_ = (sock->rx_head_ + 1) % TCP_RX_BUF_SIZE;
    }
    if (copied > 0)
        tcp__send_seg(sock, TCP_ACK, 0, 0);
    net__unlock(flags);
    return copied;
}
i64 tcp__sys_close(i64 sock_idx)
{
    if (!tcp_sockets__ || sock_idx < 0 || sock_idx >= MAX_TCP_SOCKETS)
        return -err_perm;
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[sock_idx].is_in_use_)
    {
        net__unlock(flags);
        return -err_perm;
    }
    struct tcp_socket *sock = &tcp_sockets__[sock_idx];
    if (!is_tcp_owner(sock))
    {
        net__unlock(flags);
        return -err_acces;
    }
    if (sock->state_ == _tcp_listen)
    {
        tcp__abort_listen_children_locked((int)sock_idx);
        sock->is_in_use_ = false;
        sock->state_ = _tcp_closed;
        net__unlock(flags);
        return 0;
    }
    if (sock->state_ == _tcp_established)
    {
        sock->state_ = _tcp_fin_wait_1;
        tcp__send_seg(sock, TCP_FIN | TCP_ACK, 0, 0);
    }
    else if (sock->state_ == _tcp_close_wait)
    {
        sock->state_ = _tcp_last_ack;
        tcp__send_seg(sock, TCP_FIN | TCP_ACK, 0, 0);
    }
    sock->is_in_use_ = false;
    sock->state_ = _tcp_closed;
    net__unlock(flags);
    return 0;
}
i64 tcp__sys_status(i64 sock_idx)
{
    if (!tcp_sockets__ || sock_idx < 0 || sock_idx >= MAX_TCP_SOCKETS)
        return -err_perm;
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[sock_idx].is_in_use_ || !is_tcp_owner(&tcp_sockets__[sock_idx]))
    {
        net__unlock(flags);
        return -err_perm;
    }
    i64 st = (i64)tcp_sockets__[sock_idx].state_;
    net__unlock(flags);
    return st;
}
i64 tcp__sys_rx_avail(i64 sock_idx)
{
    if (!tcp_sockets__ || sock_idx < 0 || sock_idx >= MAX_TCP_SOCKETS)
        return 0;
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[sock_idx].is_in_use_ || !is_tcp_owner(&tcp_sockets__[sock_idx]))
    {
        net__unlock(flags);
        return 0;
    }
    i64 avail = (tcp_sockets__[sock_idx].rx_head_ != tcp_sockets__[sock_idx].rx_tail_)
        ? 1
        : 0;
    net__unlock(flags);
    return avail;
}

// end