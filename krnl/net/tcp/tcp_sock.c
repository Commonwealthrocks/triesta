// tcp_sock.c
// last updated: 23/12/2026
#include "tcp_internal.h"
#include "dlib/string.h"
static bool is_tcp_ip_conflict(u32 a, u32 b)
{
    return (a == 0 || b == 0 || a == b);
}
bool is_tcp_port_busy_ip(u32 local_ip, u16 port)
{
    if (!tcp_sockets__ || port == 0)
        return false;
    irq_flags_t flags;
    net__lock(&flags);
    bool is_busy = false;
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (tcp_sockets__[i].is_in_use_ &&
            tcp_sockets__[i].state_ != _tcp_closed &&
            tcp_sockets__[i].state_ != _tcp_time_wait &&
            tcp_sockets__[i].local_port_ == port &&
            is_tcp_ip_conflict(tcp_sockets__[i].local_ip_, local_ip))
        {
            is_busy = true;
            break;
        }
    }
    net__unlock(flags);
    return is_busy;
}
bool is_tcp_port_busy(u16 port)
{
    return is_tcp_port_busy_ip(0, port);
}
int tcp__sock_connect(u32 dest_ip, u16 dest_port, u16 local_port, u32 *out_gen)
{
    if (!tcp_sockets__)
        return -err_inval;
    struct task *t = cur_task;
    u32 caller_uid = t ? (u32)t->euid_ : 0;
    irq_flags_t flags;
    net__lock(&flags);
    u16 chosen_port = (local_port != 0) ? local_port : tcp__alloc_ephem_port__();
    if (chosen_port == 0)
    {
        net__unlock(flags);
        return -err_addrnotavail;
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
        return -err_mfile;
    }
    struct tcp_socket *sock = &tcp_sockets__[sock_idx];
    memset(sock, 0, sizeof(struct tcp_socket));
    sock->is_in_use_ = true;
    u32 gen = tcp_next_gen__++;
    if (gen == 0)
        gen = tcp_next_gen__++;
    sock->gen_ = gen;
    sock->state_ = _tcp_syn_sent;
    sock->owner_uid_ = caller_uid;
    sock->local_ip_ = ((dest_ip & 0xFFU) == 127U) ? IP4(127, 0, 0, 1) : net__fetch_ip();
    sock->local_port_ = chosen_port;
    sock->remote_ip_ = dest_ip;
    sock->remote_port_ = dest_port;
    sock->seq_num_ = tcp__mk_isn();
    sock->ack_num_ = 0;
    sock->remote_window_ = 1460;
    sock->parent_listener_ = -1;
    sock->is_accepted_ = false;
    tcp__send_seg(sock, TCP_SYN, 0, 0);
    sock->last_tx_time_ = timer_ticks__;
    net__unlock(flags);
    if ((dest_ip & 0xFFU) == 127U || dest_ip == net__fetch_ip())
        net__drain_loopback();
    if (out_gen)
        *out_gen = gen;
    return sock_idx;
}
u16 tcp__reserve_ephem_port(void)
{
    if (!tcp_sockets__)
        return 0;
    irq_flags_t flags;
    net__lock(&flags);
    u16 port = tcp__alloc_ephem_port__();
    net__unlock(flags);
    return port;
}
int tcp__sock_listen_ip(u32 local_ip, u16 port, u32 *out_gen)
{
    if (!tcp_sockets__)
        return -err_inval;
    struct task *t = cur_task;
    if (port > 0 && port < 1024 && t && t->is_ring3_ && t->euid_ != 0)
        return -err_acces;
    u32 caller_uid = t ? (u32)t->euid_ : 0;
    irq_flags_t flags;
    net__lock(&flags);
    if (port == 0)
    {
        port = tcp__alloc_ephem_port__();
        if (port == 0)
        {
            net__unlock(flags);
            return -err_addrnotavail;
        }
    }
    else
    {
        for (int i = 0; i < MAX_TCP_SOCKETS; i++)
        {
            if (tcp_sockets__[i].is_in_use_ &&
                tcp_sockets__[i].state_ != _tcp_closed &&
                tcp_sockets__[i].state_ != _tcp_time_wait &&
                tcp_sockets__[i].local_port_ == port &&
                is_tcp_ip_conflict(tcp_sockets__[i].local_ip_, local_ip))
            {
                net__unlock(flags);
                return -err_addrinuse;
            }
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
        return -err_mfile;
    }
    struct tcp_socket *sock = &tcp_sockets__[sock_idx];
    memset(sock, 0, sizeof(struct tcp_socket));
    sock->is_in_use_ = true;
    u32 gen = tcp_next_gen__++;
    if (gen == 0)
        gen = tcp_next_gen__++;
    sock->gen_ = gen;
    sock->state_ = _tcp_listen;
    sock->owner_uid_ = caller_uid;
    sock->local_ip_ = local_ip;
    sock->local_port_ = port;
    sock->parent_listener_ = -1;
    net__unlock(flags);
    if (out_gen)
        *out_gen = gen;
    return sock_idx;
}
int tcp__sock_listen(u16 port, u32 *out_gen)
{
    return tcp__sock_listen_ip(0, port, out_gen);
}
int tcp__sock_accept_nb(int listen_idx, u32 listen_gen, u32 *out_client_ip, u16 *out_client_port, u32 *out_gen)
{
    if (!tcp_sockets__ || listen_idx < 0 || listen_idx >= MAX_TCP_SOCKETS)
        return -err_badf;
    net__poll();
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[listen_idx].is_in_use_ || tcp_sockets__[listen_idx].gen_ != listen_gen || tcp_sockets__[listen_idx].state_ != _tcp_listen)
    {
        net__unlock(flags);
        return -err_inval;
    }
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (tcp_sockets__[i].is_in_use_ && tcp_sockets__[i].parent_listener_ == listen_idx && (tcp_sockets__[i].state_ == _tcp_established || tcp_sockets__[i].state_ == _tcp_close_wait) && !tcp_sockets__[i].is_accepted_)
        {
            tcp_sockets__[i].is_accepted_ = true;
            u32 cgen = tcp_sockets__[i].gen_;
            if (out_client_ip)
                *out_client_ip = tcp_sockets__[i].remote_ip_;
            if (out_client_port)
                *out_client_port = tcp_sockets__[i].remote_port_;
            net__unlock(flags);
            if (out_gen)
                *out_gen = cgen;
            return i;
        }
    }
    net__unlock(flags);
    return -err_again;
}
int tcp__sock_send_nb(int idx, u32 expected_gen, const void *data, u16 len, bool is_nonblock)
{
    if (!tcp_sockets__ || idx < 0 || idx >= MAX_TCP_SOCKETS)
        return -err_badf;
    irq_flags_t flags;
    net__lock(&flags);
    struct tcp_socket *sock = &tcp_sockets__[idx];
    if (!sock->is_in_use_ || sock->gen_ != expected_gen)
    {
        net__unlock(flags);
        return -err_badf;
    }
    if (sock->is_shut_wr_)
    {
        net__unlock(flags);
        return -err_pipe;
    }
    if (sock->has_reset_rx_)
    {
        net__unlock(flags);
        return -err_connreset;
    }
    if (sock->state_ == _tcp_syn_sent || sock->state_ == _tcp_syn_received)
    {
        net__unlock(flags);
        return -err_again;
    }
    if (sock->state_ != _tcp_established && sock->state_ != _tcp_close_wait)
    {
        net__unlock(flags);
        return -err_pipe;
    }
    if (len == 0)
    {
        net__unlock(flags);
        return 0;
    }
    const u8 *src = (const u8 *)data;
    u32 gen = sock->gen_;
    bool is_lb = ((sock->remote_ip_ & 0xFFU) == 127U) || (sock->remote_ip_ == net__fetch_ip());
    int copied = 0;
    while (copied < (int)len)
    {
        int free_sp = sock->tx_head_ - sock->tx_tail_ - 1;
        if (free_sp < 0)
            free_sp += TCP_TX_BUF_SIZE;
        if (free_sp == 0)
        {
            if (copied > 0 || is_nonblock)
                break;
            u64 seen_gen = net__fetch_gen();
            tcp__poll_sock__(sock);
            net__unlock(flags);
            net__poll();
            if (cur_task && task__pending_unblocked(cur_task))
                return -err_intr;
            net__wait_gen(seen_gen, true, timer_ticks__ + 2ULL);
            net__lock(&flags);
            if (!sock->is_in_use_ || sock->gen_ != gen || sock->is_shut_wr_ || sock->has_reset_rx_ || (sock->state_ != _tcp_established && sock->state_ != _tcp_close_wait))
                break;
            continue;
        }
        int take = (int)len - copied;
        if (take > free_sp)
            take = free_sp;
        int first = TCP_TX_BUF_SIZE - sock->tx_tail_;
        if (first > take)
            first = take;
        memcpy(sock->tx_buf_ + sock->tx_tail_, src + copied, (usize)first);
        int second = take - first;
        if (second > 0)
            memcpy(sock->tx_buf_, src + copied + first, (usize)second);
        sock->tx_tail_ = (sock->tx_tail_ + take) % TCP_TX_BUF_SIZE;
        copied += take;
    }
    if (copied > 0)
    {
        tcp__poll_sock__(sock);
        net__unlock(flags);
        if (is_lb)
            net__drain_loopback();
        return copied;
    }
    int err = sock->has_reset_rx_ ? -err_connreset : (sock->is_shut_wr_ ? -err_pipe : -err_again);
    net__unlock(flags);
    return err;
}
int tcp__sock_recv_nb(int idx, u32 expected_gen, void *out_buf, u16 max_len, bool is_peek)
{
    if (!tcp_sockets__ || idx < 0 || idx >= MAX_TCP_SOCKETS)
        return -err_badf;
    net__poll();
    irq_flags_t flags;
    net__lock(&flags);
    struct tcp_socket *sock = &tcp_sockets__[idx];
    if (!sock->is_in_use_ || sock->gen_ != expected_gen)
    {
        net__unlock(flags);
        return -err_badf;
    }
    if (sock->is_shut_rd_)
    {
        net__unlock(flags);
        return 0;
    }
    if (sock->rx_head_ == sock->rx_tail_)
    {
        if (sock->has_reset_rx_)
        {
            int e = sock->so_error_ ? -sock->so_error_ : -err_connreset;
            sock->so_error_ = 0;
            net__unlock(flags);
            return e;
        }
        if (sock->state_ == _tcp_close_wait || sock->state_ == _tcp_closed || sock->state_ == _tcp_time_wait || sock->state_ == _tcp_last_ack || sock->state_ == _tcp_closing)
        {
            net__unlock(flags);
            return 0;
        }
        net__unlock(flags);
        return -err_again;
    }
    int avail = sock->rx_tail_ - sock->rx_head_;
    if (avail < 0)
        avail += TCP_RX_BUF_SIZE;
    int copied = (avail < (int)max_len) ? avail : (int)max_len;
    u8 *dst = (u8 *)out_buf;
    if (dst && copied > 0)
    {
        int first = TCP_RX_BUF_SIZE - sock->rx_head_;
        if (first > copied)
            first = copied;
        memcpy(dst, sock->rx_buf_ + sock->rx_head_, (usize)first);
        int second = copied - first;
        if (second > 0)
            memcpy(dst + first, sock->rx_buf_, (usize)second);
    }
    bool is_lb = ((sock->remote_ip_ & 0xFFU) == 127U) || (sock->remote_ip_ == net__fetch_ip());
    if (!is_peek && copied > 0)
    {
        sock->rx_head_ = (sock->rx_head_ + copied) % TCP_RX_BUF_SIZE;
        tcp__send_seg(sock, TCP_ACK, 0, 0);
    }
    net__unlock(flags);
    if (!is_peek && copied > 0 && is_lb)
        net__drain_loopback();
    return copied;
}
int tcp__sock_shutdown(int idx, u32 expected_gen, int how)
{
    if (!tcp_sockets__ || idx < 0 || idx >= MAX_TCP_SOCKETS)
        return -err_badf;
    irq_flags_t flags;
    net__lock(&flags);
    struct tcp_socket *sock = &tcp_sockets__[idx];
    if (!sock->is_in_use_ || sock->gen_ != expected_gen)
    {
        net__unlock(flags);
        return -err_badf;
    }
    if (how == 0 || how == 2)
        sock->is_shut_rd_ = true;
    bool is_lb = ((sock->remote_ip_ & 0xFFU) == 127U) || (sock->remote_ip_ == net__fetch_ip());
    if (how == 1 || how == 2)
    {
        if (!sock->is_shut_wr_)
        {
            sock->is_shut_wr_ = true;
            if (sock->state_ == _tcp_established || sock->state_ == _tcp_close_wait)
            {
                if (sock->tx_head_ == sock->tx_tail_)
                {
                    sock->state_ = (sock->state_ == _tcp_established) ? _tcp_fin_wait_1 : _tcp_last_ack;
                    tcp__send_seg(sock, TCP_FIN | TCP_ACK, 0, 0);
                }
                else
                {
                    sock->has_fin_pending_ = true;
                    tcp__poll_sock__(sock);
                }
            }
        }
    }
    net__unlock(flags);
    if (is_lb)
        net__drain_loopback();
    net__notify();
    return 0;
}
void tcp__abort_listen_children_locked(int listener_idx)
{
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        struct tcp_socket *c = &tcp_sockets__[i];
        if (c->is_in_use_ && c->parent_listener_ == listener_idx && !c->is_accepted_)
        {
            if (c->state_ == _tcp_syn_received || c->state_ == _tcp_established || c->state_ == _tcp_close_wait)
                tcp__send_seg(c, TCP_RST | TCP_ACK, 0, 0);
            c->is_in_use_ = false;
            c->state_ = _tcp_closed;
            c->parent_listener_ = -1;
        }
    }
}
void tcp__sock_close(int idx, u32 expected_gen)
{
    if (!tcp_sockets__ || idx < 0 || idx >= MAX_TCP_SOCKETS)
        return;
    irq_flags_t flags;
    net__lock(&flags);
    struct tcp_socket *sock = &tcp_sockets__[idx];
    if (!sock->is_in_use_ || sock->gen_ != expected_gen)
    {
        net__unlock(flags);
        return;
    }
    bool is_lb = ((sock->remote_ip_ & 0xFFU) == 127U) || (sock->remote_ip_ == net__fetch_ip());
    if (sock->state_ == _tcp_listen)
        tcp__abort_listen_children_locked(idx);
    else if ((sock->state_ == _tcp_established || sock->state_ == _tcp_close_wait) && sock->tx_head_ != sock->tx_tail_)
    {
        sock->is_shut_rd_ = true;
        sock->is_shut_wr_ = true;
        sock->has_fin_pending_ = true;
        sock->is_orphaned_ = true;
        sock->parent_listener_ = -1;
        sock->is_accepted_ = true;
        tcp__poll_sock__(sock);
        net__unlock(flags);
        if (is_lb)
            net__drain_loopback();
        net__notify();
        return;
    }
    else if ((sock->state_ == _tcp_established || sock->state_ == _tcp_close_wait) && !sock->is_shut_wr_)
        tcp__send_seg(sock, TCP_FIN | TCP_ACK, 0, 0);
    sock->is_in_use_ = false;
    sock->state_ = _tcp_closed;
    net__unlock(flags);
    if (is_lb)
        net__drain_loopback();
    net__notify();
}
int tcp__sock_poll_state(int idx, u32 expected_gen)
{
    if (!tcp_sockets__ || idx < 0 || idx >= MAX_TCP_SOCKETS)
        return 0x008;
    net__poll();
    irq_flags_t flags;
    net__lock(&flags);
    struct tcp_socket *sock = &tcp_sockets__[idx];
    if (!sock->is_in_use_ || sock->gen_ != expected_gen)
    {
        net__unlock(flags);
        return 0x010 | 0x008;
    }
    int ev = 0;
    if (sock->state_ == _tcp_listen)
    {
        for (int i = 0; i < MAX_TCP_SOCKETS; i++)
        {
            if (tcp_sockets__[i].is_in_use_ && tcp_sockets__[i].parent_listener_ == idx && (tcp_sockets__[i].state_ == _tcp_established || tcp_sockets__[i].state_ == _tcp_close_wait) && !tcp_sockets__[i].is_accepted_)
            {
                ev |= 0x001;
                break;
            }
        }
        net__unlock(flags);
        return ev;
    }
    if (sock->rx_head_ != sock->rx_tail_)
        ev |= 0x001;
    if (sock->state_ == _tcp_established || sock->state_ == _tcp_close_wait)
    {
        int next_tail = (sock->tx_tail_ + 1) % TCP_TX_BUF_SIZE;
        if (next_tail != sock->tx_head_ && !sock->is_shut_wr_)
            ev |= 0x004;
    }
    if (sock->state_ == _tcp_close_wait)
    {
        ev |= 0x001 | 0x2000;
        if (sock->is_shut_wr_)
            ev |= 0x010;
    }
    else if (sock->state_ == _tcp_closed || sock->state_ == _tcp_time_wait || sock->state_ == _tcp_last_ack || sock->state_ == _tcp_closing)
    {
        ev |= 0x001 | 0x010 | 0x2000;
    }
    if (sock->has_reset_rx_ || sock->so_error_ != 0)
        ev |= 0x008 | 0x001 | 0x004;
    net__unlock(flags);
    return ev;
}
int tcp__sock_fetch_addr(int idx, u32 expected_gen, bool is_peer, u32 *out_ip, u16 *out_port)
{
    if (!tcp_sockets__ || idx < 0 || idx >= MAX_TCP_SOCKETS)
        return -err_badf;
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[idx].is_in_use_ || tcp_sockets__[idx].gen_ != expected_gen)
    {
        net__unlock(flags);
        return -err_badf;
    }
    if (is_peer)
    {
        if (tcp_sockets__[idx].state_ == _tcp_listen || tcp_sockets__[idx].remote_ip_ == 0)
        {
            net__unlock(flags);
            return -err_notconn;
        }
        if (out_ip)
            *out_ip = tcp_sockets__[idx].remote_ip_;
        if (out_port)
            *out_port = tcp_sockets__[idx].remote_port_;
    }
    else
    {
        if (out_ip)
            *out_ip = tcp_sockets__[idx].local_ip_;
        if (out_port)
            *out_port = tcp_sockets__[idx].local_port_;
    }
    net__unlock(flags);
    return 0;
}
int tcp__sock_fetch_so_error(int idx, u32 expected_gen, bool should_clear)
{
    if (!tcp_sockets__ || idx < 0 || idx >= MAX_TCP_SOCKETS)
        return err_badf;
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__[idx].is_in_use_ || tcp_sockets__[idx].gen_ != expected_gen)
    {
        net__unlock(flags);
        return err_badf;
    }
    int e = tcp_sockets__[idx].so_error_;
    if (should_clear)
        tcp_sockets__[idx].so_error_ = 0;
    net__unlock(flags);
    return e;
}
int tcp__sock_rx_avail(int idx, u32 expected_gen)
{
    if (!tcp_sockets__ || idx < 0 || idx >= MAX_TCP_SOCKETS)
        return 0;
    irq_flags_t flags;
    net__lock(&flags);
    int avail = 0;
    if (tcp_sockets__[idx].is_in_use_ && tcp_sockets__[idx].gen_ == expected_gen)
        avail = (tcp_sockets__[idx].rx_tail_ - tcp_sockets__[idx].rx_head_ + TCP_RX_BUF_SIZE) % TCP_RX_BUF_SIZE;
    net__unlock(flags);
    return avail;
}

// end