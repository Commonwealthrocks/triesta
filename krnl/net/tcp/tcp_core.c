// tcp_core.c
// last updated: 22/12/2026
#include "tcp_internal.h"
#include "mm/heap.h"
#include "dlib/string.h"
struct tcp_socket *tcp_sockets__ = 0;
u32 tcp_next_gen__ = 1;
bool is_tcp_owner(const struct tcp_socket *sock)
{
    struct task *t = cur_task;
    if (!t || !t->is_ring3_ || t->euid_ == 0)
        return true;
    return sock->owner_uid_ == (u32)t->euid_;
}
// locked: caller must hold net_raw_lock__ ->
u16 tcp__alloc_ephem_port__(void)
{
    for (int tries = 0; tries < 64; tries++)
    {
        u16 r = 0;
        csprng__fetch_bytes(&r, sizeof(r));
        u16 candidate = (u16)(49152 + (r % 16384));
        bool is_used = false;
        for (int i = 0; i < MAX_TCP_SOCKETS; i++)
        {
            if (tcp_sockets__[i].is_in_use_ && tcp_sockets__[i].local_port_ == candidate)
            {
                is_used = true;
                break;
            }
        }
        if (!is_used)
            return candidate;
    }
    for (u16 candidate = 49152; candidate < 65535; candidate++)
    {
        bool is_used = false;
        for (int i = 0; i < MAX_TCP_SOCKETS; i++)
        {
            if (tcp_sockets__[i].is_in_use_ && tcp_sockets__[i].local_port_ == candidate)
            {
                is_used = true;
                break;
            }
        }
        if (!is_used)
            return candidate;
    }
    return 0;
}
u32 tcp__mk_isn(void)
{
    u32 isn = 0;
    csprng__fetch_bytes(&isn, sizeof(isn));
    if (isn == 0)
        isn = 1000U + (u32)(timer_ticks__ * 37ULL);
    return isn;
}
void tcp__init(void)
{
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__)
        tcp_sockets__ = (struct tcp_socket *)malloc_kern(sizeof(struct tcp_socket) * MAX_TCP_SOCKETS);
    if (!tcp_sockets__)
    {
        net__unlock(flags);
        return;
    }
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        tcp_sockets__[i].is_in_use_ = false;
        tcp_sockets__[i].state_ = _tcp_closed;
        tcp_sockets__[i].owner_uid_ = 0;
        tcp_sockets__[i].parent_listener_ = -1;
        tcp_sockets__[i].is_accepted_ = false;
    }
    net__unlock(flags);
}
static u16 calc_tcp_cksum(u32 local_ip, u32 remote_ip, struct tcp_hdr *tcp, const void *data, u16 data_len)
{
    if (data_len > 1460)
        return 0;
    u16 tcp_total_len = (u16)(sizeof(struct tcp_hdr) + data_len);
    u32 total_buf_len = (u32)sizeof(struct tcp_pseudo_hdr) + tcp_total_len;
    u8 *buf = (u8 *)malloc_kern(total_buf_len);
    if (!buf)
        return 0;
    struct tcp_pseudo_hdr *ph = (struct tcp_pseudo_hdr *)buf;
    ph->src_ip_ = local_ip;
    ph->dest_ip_ = remote_ip;
    ph->zeros_ = 0;
    ph->proto_ = IPV4_PROTO_TCP;
    ph->tcp_len_ = net__htons(tcp_total_len);
    memcpy(buf + sizeof(struct tcp_pseudo_hdr), tcp, sizeof(struct tcp_hdr));
    if (data && data_len > 0)
        memcpy(buf + sizeof(struct tcp_pseudo_hdr) + sizeof(struct tcp_hdr), data, data_len);
    u16 csum = net__cksum(buf, (int)total_buf_len);
    mfree_kern(buf);
    return csum;
}
bool is_tcp_cksum_valid(u32 src_ip, u32 dest_ip, const void *tcp_pkt, u16 tcp_len)
{
    if (tcp_len < sizeof(struct tcp_hdr) || tcp_len > 1480)
        return false;
    u32 total_buf_len = (u32)sizeof(struct tcp_pseudo_hdr) + tcp_len;
    u8 *buf = (u8 *)malloc_kern(total_buf_len);
    if (!buf)
        return false;
    struct tcp_pseudo_hdr *ph = (struct tcp_pseudo_hdr *)buf;
    ph->src_ip_ = src_ip;
    ph->dest_ip_ = dest_ip;
    ph->zeros_ = 0;
    ph->proto_ = IPV4_PROTO_TCP;
    ph->tcp_len_ = net__htons(tcp_len);
    memcpy(buf + sizeof(struct tcp_pseudo_hdr), tcp_pkt, tcp_len);
    u16 csum = net__cksum(buf, (int)total_buf_len);
    mfree_kern(buf);
    return csum == 0;
}
bool tcp__send_raw(u32 local_ip, u32 remote_ip, u16 local_port, u16 remote_port, u32 seq_num, u32 ack_num, u16 window_size, u8 flags, const void *data, u16 data_len)
{
    u8 options_len = 0;
    u8 options[4];
    if (flags == TCP_SYN)
    {
        options_len = 4;
        options[0] = 2;
        options[1] = 4;
        options[2] = 0x05;
        options[3] = 0xB4;
    }
    if ((u32)sizeof(struct tcp_hdr) + options_len + data_len > 1480)
        return false;
    u16 tcp_total_len = (u16)(sizeof(struct tcp_hdr) + options_len + data_len);
    u8 *packet = (u8 *)malloc_kern(tcp_total_len);
    if (!packet)
        return false;
    struct tcp_hdr *tcp = (struct tcp_hdr *)packet;
    tcp->src_port_ = net__htons(local_port);
    tcp->dest_port_ = net__htons(remote_port);
    tcp->seq_num_ = net__htonl(seq_num);
    tcp->ack_num_ = net__htonl(ack_num);
    tcp->data_offset_ = (u8)(((sizeof(struct tcp_hdr) + options_len) / 4) << 4);
    tcp->flags_ = flags;
    tcp->window_size_ = net__htons(window_size);
    tcp->checksum_ = 0;
    tcp->urgent_ptr_ = 0;
    if (options_len > 0)
        memcpy(packet + sizeof(struct tcp_hdr), options, options_len);
    if (data && data_len > 0)
        memcpy(packet + sizeof(struct tcp_hdr) + options_len, data, data_len);
    tcp->checksum_ = calc_tcp_cksum(local_ip, remote_ip, tcp, (const u8 *)packet + sizeof(struct tcp_hdr), (u16)(options_len + data_len));
    ipv4__send(remote_ip, IPV4_PROTO_TCP, packet, tcp_total_len);
    mfree_kern(packet);
    return true;
}
bool tcp__send_seg(struct tcp_socket *sock, u8 flags, const void *data, u16 data_len)
{
    int avail = sock->rx_head_ - sock->rx_tail_ - 1;
    if (avail < 0)
        avail += TCP_RX_BUF_SIZE;
    if (!tcp__send_raw(sock->local_ip_, sock->remote_ip_, sock->local_port_, sock->remote_port_, sock->seq_num_, sock->ack_num_, (u16)avail, flags, data, data_len))
        return false;
    sock->seq_num_ += data_len;
    if (flags & (TCP_SYN | TCP_FIN))
        sock->seq_num_ += 1;
    return true;
}
// locked: caller must hold net_raw_lock__ ->
void tcp__poll_sock__(struct tcp_socket *sock)
{
    if (!sock->is_in_use_)
        return;
    if (sock->state_ != _tcp_established &&
        sock->state_ != _tcp_close_wait &&
        sock->state_ != _tcp_fin_wait_1)
        return;
    int unacked = (sock->tx_nxt_ - sock->tx_head_ + TCP_TX_BUF_SIZE) %
                  TCP_TX_BUF_SIZE;
    if (unacked > 0 && (timer_ticks__ - sock->last_tx_time_) > 200)
    {
        if (sock->retransmits_ >= 10)
        {
            sock->so_error_ = err_timedout;
            sock->state_ = _tcp_closed;
            if (sock->is_orphaned_)
                sock->is_in_use_ = false;
            return;
        }
        sock->seq_num_ -= (u32)unacked;
        sock->tx_nxt_ = sock->tx_head_;
        sock->retransmits_++;
        sock->last_tx_time_ = timer_ticks__;
        unacked = 0;
    }
    int available = (sock->tx_tail_ - sock->tx_nxt_ + TCP_TX_BUF_SIZE) %
                    TCP_TX_BUF_SIZE;
    if (sock->remote_window_ > 0)
    {
        sock->persist_probes_ = 0;
        sock->last_persist_time_ = 0;
    }
    else if (available > 0 && unacked == 0)
    {
        if (sock->last_persist_time_ == 0)
            sock->last_persist_time_ = timer_ticks__;
        else if ((timer_ticks__ - sock->last_persist_time_) > 250ULL)
        {
            if (sock->persist_probes_ >= 10)
            {
                sock->so_error_ = err_timedout;
                sock->state_ = _tcp_closed;
                if (sock->is_orphaned_)
                    sock->is_in_use_ = false;
                return;
            }
            int avail_rx = sock->rx_head_ - sock->rx_tail_ - 1;
            if (avail_rx < 0)
                avail_rx += TCP_RX_BUF_SIZE;
            // zero-window persist probe with seq_num - 1
            tcp__send_raw(sock->local_ip_, sock->remote_ip_, sock->local_port_, sock->remote_port_, sock->seq_num_ - 1U, sock->ack_num_, (u16)avail_rx, TCP_ACK, 0, 0);
            sock->persist_probes_++;
            sock->last_persist_time_ = timer_ticks__;
        }
    }
    if (available > 0 && unacked < sock->remote_window_)
    {
        u8 *chunk = (u8 *)malloc_kern(1460);
        if (chunk)
        {
            int burst = 0;
            while (available > 0 && unacked < sock->remote_window_ && burst < 8)
            {
                int to_send = available;
                int window_space = sock->remote_window_ - unacked;
                if (to_send > window_space)
                    to_send = window_space;
                if (to_send > 1460)
                    to_send = 1460;
                if (to_send <= 0)
                    break;
                int cur = sock->tx_nxt_;
                for (int i = 0; i < to_send; i++)
                {
                    chunk[i] = sock->tx_buf_[cur];
                    cur = (cur + 1) % TCP_TX_BUF_SIZE;
                }
                if (!tcp__send_seg(sock, TCP_PSH | TCP_ACK, chunk, (u16)to_send))
                    break;
                sock->tx_nxt_ = cur;
                sock->last_tx_time_ = timer_ticks__;
                unacked += to_send;
                available -= to_send;
                burst++;
            }
            mfree_kern(chunk);
        }
    }
    if (sock->has_fin_pending_ && sock->tx_head_ == sock->tx_tail_)
    {
        sock->has_fin_pending_ = false;
        sock->last_tx_time_ = timer_ticks__;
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
    }
    else if (!sock->has_fin_pending_ && unacked == 0 &&
             sock->state_ == _tcp_fin_wait_1 &&
             (timer_ticks__ - sock->last_tx_time_) > 200)
    {
        sock->retransmits_++;
        if (sock->retransmits_ >= 10)
        {
            sock->so_error_ = err_timedout;
            sock->state_ = _tcp_closed;
            if (sock->is_orphaned_)
                sock->is_in_use_ = false;
            return;
        }
        sock->seq_num_--;
        if (!tcp__send_seg(sock, TCP_FIN | TCP_ACK, 0, 0))
            sock->seq_num_++;
        sock->last_tx_time_ = timer_ticks__;
    }
}
void tcp__poll_all(void)
{
    irq_flags_t flags;
    net__lock(&flags);
    if (!tcp_sockets__ || (u64)tcp_sockets__ == ~0ULL)
    {
        net__unlock(flags);
        return;
    }
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (!tcp_sockets__[i].is_in_use_)
            continue;
        if (tcp_sockets__[i].state_ == _tcp_established || tcp_sockets__[i].state_ == _tcp_close_wait || tcp_sockets__[i].state_ == _tcp_fin_wait_1)
            tcp__poll_sock__(&tcp_sockets__[i]);
        else if (tcp_sockets__[i].state_ == _tcp_last_ack || tcp_sockets__[i].state_ == _tcp_closing)
        {
            if ((timer_ticks__ - tcp_sockets__[i].last_tx_time_) > 200)
            {
                tcp_sockets__[i].retransmits_++;
                if (tcp_sockets__[i].retransmits_ >= 10)
                {
                    tcp_sockets__[i].so_error_ = err_timedout;
                    tcp_sockets__[i].state_ = _tcp_closed;
                    if (tcp_sockets__[i].is_orphaned_)
                        tcp_sockets__[i].is_in_use_ = false;
                    continue;
                }
                tcp_sockets__[i].seq_num_--;
                if (!tcp__send_seg(&tcp_sockets__[i], TCP_FIN | TCP_ACK, 0, 0))
                    tcp_sockets__[i].seq_num_++;
                tcp_sockets__[i].last_tx_time_ = timer_ticks__;
            }
        }
        else if (tcp_sockets__[i].state_ == _tcp_fin_wait_2)
        {
            u64 fw2_lim = tcp_sockets__[i].is_orphaned_ ? 3000ULL : 15000ULL;
            if ((timer_ticks__ - tcp_sockets__[i].last_tx_time_) > fw2_lim)
            {
                tcp_sockets__[i].so_error_ = err_timedout;
                tcp_sockets__[i].state_ = _tcp_closed;
                if ((tcp_sockets__[i].parent_listener_ >= 0 && !tcp_sockets__[i].is_accepted_) ||
                    tcp_sockets__[i].is_orphaned_)
                {
                    tcp_sockets__[i].is_in_use_ = false;
                    tcp_sockets__[i].parent_listener_ = -1;
                }
            }
        }
        else if (tcp_sockets__[i].state_ == _tcp_syn_sent)
        {
            if ((timer_ticks__ - tcp_sockets__[i].last_tx_time_) > 125)
            {
                tcp_sockets__[i].retransmits_++;
                if (tcp_sockets__[i].retransmits_ >= 10)
                {
                    tcp_sockets__[i].so_error_ = err_timedout;
                    tcp_sockets__[i].state_ = _tcp_closed;
                    continue;
                }
                tcp_sockets__[i].seq_num_--;
                if (!tcp__send_seg(&tcp_sockets__[i], TCP_SYN, 0, 0))
                    tcp_sockets__[i].seq_num_++;
                tcp_sockets__[i].last_tx_time_ = timer_ticks__;
            }
        }
        else if (tcp_sockets__[i].state_ == _tcp_syn_received)
        {
            if ((timer_ticks__ - tcp_sockets__[i].last_tx_time_) > 500)
            {
                tcp_sockets__[i].retransmits_++;
                if (tcp_sockets__[i].retransmits_ >= 5)
                {
                    tcp_sockets__[i].is_in_use_ = false;
                    tcp_sockets__[i].state_ = _tcp_closed;
                    continue;
                }
                tcp_sockets__[i].seq_num_--;
                if (!tcp__send_seg(&tcp_sockets__[i], TCP_SYN | TCP_ACK, 0, 0))
                    tcp_sockets__[i].seq_num_++;
                tcp_sockets__[i].last_tx_time_ = timer_ticks__;
            }
        }
        else if (tcp_sockets__[i].state_ == _tcp_time_wait)
        {
            u64 tw_lim = tcp_sockets__[i].is_orphaned_ ? 100ULL : 500ULL;
            if ((timer_ticks__ - tcp_sockets__[i].last_tx_time_) > tw_lim)
            {
                tcp_sockets__[i].state_ = _tcp_closed;
                if ((tcp_sockets__[i].parent_listener_ >= 0 && !tcp_sockets__[i].is_accepted_) ||
                    tcp_sockets__[i].is_orphaned_)
                {
                    tcp_sockets__[i].is_in_use_ = false;
                    tcp_sockets__[i].parent_listener_ = -1;
                }
            }
        }
        else if (tcp_sockets__[i].state_ == _tcp_closed && tcp_sockets__[i].is_orphaned_)
        {
            tcp_sockets__[i].is_in_use_ = false;
        }
    }
    net__unlock(flags);
}

// end