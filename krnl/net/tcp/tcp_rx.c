// tcp_rx.c
// last updated: 26/12/2026
#include "tcp_internal.h"
#include "dlib/string.h"
// locked: caller must hold net_raw_lock__ ->
static void tcp__accept_rx_data(struct tcp_socket *sock, const u8 *data, u16 data_len, u32 seq)
{
    if (data_len == 0)
        return;
    if (seq == sock->ack_num_)
    {
        if (sock->is_shut_rd_)
        {
            sock->ack_num_ += (u32)data_len;
            tcp__send_seg(sock, TCP_ACK, 0, 0);
            return;
        }
        int free_sp = sock->rx_head_ - sock->rx_tail_ - 1;
        if (free_sp < 0)
            free_sp += TCP_RX_BUF_SIZE;
        int accepted = ((int)data_len < free_sp) ? (int)data_len : free_sp;
        if (accepted > 0)
        {
            int first = TCP_RX_BUF_SIZE - sock->rx_tail_;
            if (first > accepted)
                first = accepted;
            memcpy(sock->rx_buf_ + sock->rx_tail_, data, (usize)first);
            int second = accepted - first;
            if (second > 0)
                memcpy(sock->rx_buf_, data + first, (usize)second);
            sock->rx_tail_ = (sock->rx_tail_ + accepted) % TCP_RX_BUF_SIZE;
        }
        sock->ack_num_ += (u32)accepted;
        tcp__send_seg(sock, TCP_ACK, 0, 0);
    }
    else
    {
        tcp__send_seg(sock, TCP_ACK, 0, 0);
    }
}
void tcp__recv(const struct ipv4_hdr *ip, const void *payload, u16 len)
{
    if (!tcp_sockets__)
        return;
    if (len < sizeof(struct tcp_hdr))
        return;
    const struct tcp_hdr *tcp = (const struct tcp_hdr *)payload;
    u16 src_port = net__ntohs(tcp->src_port_);
    u16 dest_port = net__ntohs(tcp->dest_port_);
    u32 seq = net__ntohl(tcp->seq_num_);
    u32 ack = net__ntohl(tcp->ack_num_);
    u16 win = net__ntohs(tcp->window_size_);
    u8 header_len = (u8)((tcp->data_offset_ >> 4) * 4);
    if (header_len < sizeof(struct tcp_hdr) || header_len > len)
        return;
    if (!is_tcp_cksum_valid(ip->src_ip_, ip->dest_ip_, payload, len))
        return;
    u16 data_len = (u16)(len - header_len);
    const u8 *data = (const u8 *)payload + header_len;
    irq_flags_t flags;
    net__lock(&flags);
    struct tcp_socket *sock = 0;
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (tcp_sockets__[i].is_in_use_ &&
            tcp_sockets__[i].state_ != _tcp_listen &&
            tcp_sockets__[i].state_ != _tcp_closed &&
            tcp_sockets__[i].local_port_ == dest_port &&
            tcp_sockets__[i].remote_ip_ == ip->src_ip_ &&
            tcp_sockets__[i].remote_port_ == src_port)
        {
            sock = &tcp_sockets__[i];
            break;
        }
    }
    if (!sock)
    {
        // accept only pure syn packets for new connections
        if ((tcp->flags_ & (TCP_SYN | TCP_ACK | TCP_RST | TCP_FIN)) == TCP_SYN)
        {
            int listener_idx = -1;
            int wild_idx = -1;
            for (int i = 0; i < MAX_TCP_SOCKETS; i++)
            {
                if (!tcp_sockets__[i].is_in_use_ ||
                    tcp_sockets__[i].state_ != _tcp_listen ||
                    tcp_sockets__[i].local_port_ != dest_port)
                    continue;
                if (tcp_sockets__[i].local_ip_ == ip->dest_ip_)
                {
                    listener_idx = i;
                    break;
                }
                if (tcp_sockets__[i].local_ip_ == 0 && wild_idx < 0)
                    wild_idx = i;
            }
            if (listener_idx < 0)
                listener_idx = wild_idx;
            if (listener_idx >= 0)
            {
                int syn_count = 0;
                int unacc_count = 0;
                for (int i = 0; i < MAX_TCP_SOCKETS; i++)
                {
                    if (tcp_sockets__[i].is_in_use_ && tcp_sockets__[i].parent_listener_ == listener_idx)
                    {
                        if (tcp_sockets__[i].state_ == _tcp_syn_received)
                            syn_count++;
                        if (!tcp_sockets__[i].is_accepted_)
                            unacc_count++;
                    }
                }
                if (syn_count >= 64 || unacc_count >= 128)
                {
                    net__unlock(flags);
                    return;
                }
                int new_idx = -1;
                for (int i = 0; i < MAX_TCP_SOCKETS; i++)
                {
                    if (!tcp_sockets__[i].is_in_use_)
                    {
                        new_idx = i;
                        break;
                    }
                }
                if (new_idx >= 0)
                {
                    struct tcp_socket *ns = &tcp_sockets__[new_idx];
                    memset(ns, 0, sizeof(struct tcp_socket));
                    ns->is_in_use_ = true;
                    ns->gen_ = tcp_next_gen__++;
                    ns->state_ = _tcp_syn_received;
                    ns->owner_uid_ = tcp_sockets__[listener_idx].owner_uid_;
                    ns->local_ip_ = ip->dest_ip_ ? ip->dest_ip_ : net__fetch_ip();
                    ns->local_port_ = dest_port;
                    ns->remote_ip_ = ip->src_ip_;
                    ns->remote_port_ = src_port;
                    ns->seq_num_ = tcp__mk_isn();
                    ns->ack_num_ = seq + 1;
                    ns->remote_window_ = win ? win : 1460;
                    ns->parent_listener_ = listener_idx;
                    ns->is_accepted_ = false;
                    ns->last_tx_time_ = timer_ticks__;
                    tcp__send_seg(ns, TCP_SYN | TCP_ACK, 0, 0);
                    net__unlock(flags);
                    return;
                }
            }
            else if ((ip->dest_ip_ & 0xFFU) == 127U || ip->dest_ip_ == net__fetch_ip())
                tcp__send_raw(ip->dest_ip_, ip->src_ip_, dest_port, src_port, 0, seq + 1, 0, TCP_RST | TCP_ACK, 0, 0);
        }
        net__unlock(flags);
        return;
    }
    if (tcp->flags_ & TCP_RST)
    {
        bool rst_valid = false;
        if (sock->state_ == _tcp_syn_sent)
            rst_valid = ((tcp->flags_ & TCP_ACK) != 0 && ack == sock->seq_num_);
        else
            rst_valid = (seq == sock->ack_num_) || ((u32)(seq - sock->ack_num_) <= 16383U);
        if (!rst_valid)
        {
            net__unlock(flags);
            return;
        }
        sock->so_error_ = (sock->state_ == _tcp_syn_sent) ? err_connrefused : err_connreset;
        sock->has_reset_rx_ = true;
        sock->state_ = _tcp_closed;
        if ((sock->parent_listener_ >= 0 && !sock->is_accepted_) || sock->is_orphaned_)
        {
            sock->is_in_use_ = false;
            sock->parent_listener_ = -1;
        }
        net__unlock(flags);
        net__notify();
        return;
    }
    if ((tcp->flags_ & TCP_ACK) && (sock->state_ == _tcp_established || sock->state_ == _tcp_fin_wait_1 || sock->state_ == _tcp_fin_wait_2 || sock->state_ == _tcp_close_wait || sock->state_ == _tcp_last_ack || sock->state_ == _tcp_closing))
    {
        int unacked = (sock->tx_nxt_ - sock->tx_head_ + TCP_TX_BUF_SIZE) % TCP_TX_BUF_SIZE;
        u32 head_seq = sock->seq_num_ - (u32)unacked;
        bool is_seq_in_win = (seq == sock->ack_num_) || ((u32)(seq - sock->ack_num_) <= 16383U);
        bool is_ack_ok = ((i32)(ack - head_seq) >= 0) && ((i32)(ack - sock->seq_num_) <= 0);
        if (is_seq_in_win && is_ack_ok)
            sock->remote_window_ = win;
        if (unacked > 0 && is_seq_in_win)
        {
            i32 ack_diff = (i32)(ack - head_seq);
            if (ack_diff > 0 && ack_diff <= unacked)
            {
                sock->tx_head_ = (sock->tx_head_ + ack_diff) % TCP_TX_BUF_SIZE;
                sock->retransmits_ = 0;
                if (sock->has_fin_pending_ && sock->tx_head_ == sock->tx_tail_)
                {
                    sock->has_fin_pending_ = false;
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
            }
        }
    }
    switch (sock->state_)
    {
    case _tcp_syn_received:
        if ((tcp->flags_ & TCP_ACK) && ack == sock->seq_num_)
        {
            sock->remote_window_ = win;
            sock->state_ = _tcp_established;
            if (data_len > 0 || (tcp->flags_ & TCP_FIN))
                goto rx_established;
        }
        break;
    case _tcp_syn_sent:
        if ((tcp->flags_ & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK) &&
            ack == sock->seq_num_)
        {
            sock->remote_window_ = win;
            sock->ack_num_ = seq + 1;
            sock->state_ = _tcp_established;
            tcp__send_seg(sock, TCP_ACK, 0, 0);
        }
        break;
    case _tcp_established:
    rx_established:
        tcp__accept_rx_data(sock, data, data_len, seq);
        if ((tcp->flags_ & TCP_FIN) && seq + data_len == sock->ack_num_)
        {
            sock->ack_num_++;
            sock->state_ = _tcp_close_wait;
            tcp__send_seg(sock, TCP_ACK, 0, 0);
        }
        break;
    case _tcp_fin_wait_1:
        {
            bool is_our_fin_acked = ((tcp->flags_ & TCP_ACK) && ack == sock->seq_num_);
            if (is_our_fin_acked)
            {
                sock->state_ = _tcp_fin_wait_2;
                sock->last_tx_time_ = timer_ticks__;
            }
            tcp__accept_rx_data(sock, data, data_len, seq);
            if ((tcp->flags_ & TCP_FIN) && seq + data_len == sock->ack_num_)
            {
                sock->ack_num_++;
                tcp__send_seg(sock, TCP_ACK, 0, 0);
                sock->state_ = is_our_fin_acked ? _tcp_time_wait : _tcp_closing;
                sock->last_tx_time_ = timer_ticks__;
            }
        }
        break;
    case _tcp_closing:
        if ((tcp->flags_ & TCP_ACK) && ack == sock->seq_num_)
        {
            sock->state_ = _tcp_time_wait;
            sock->last_tx_time_ = timer_ticks__;
        }
        break;
    case _tcp_fin_wait_2:
        tcp__accept_rx_data(sock, data, data_len, seq);
        if ((tcp->flags_ & TCP_FIN) && seq + data_len == sock->ack_num_)
        {
            sock->ack_num_++;
            tcp__send_seg(sock, TCP_ACK, 0, 0);
            sock->state_ = _tcp_time_wait;
            sock->last_tx_time_ = timer_ticks__;
        }
        break;
    case _tcp_last_ack:
        if ((tcp->flags_ & TCP_ACK) && ack == sock->seq_num_)
        {
            sock->state_ = _tcp_closed;
            if (sock->is_orphaned_)
                sock->is_in_use_ = false;
        }
        break;
    default:
        break;
    }
    net__unlock(flags);
    net__notify();
}

// end