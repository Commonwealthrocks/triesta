// udp.c
// last updated: 27/12/2026
#include "udp.h"
#include "net.h"
#include "net/dhcp.h"
#include "posix/errno.h"
#include "crypto/random.h"
#include "core/task.h"
#include "mm/heap.h"
#include "dlib/string.h"
#define MAX_UDP_SOCKETS 128
#define UDP_QUEUE_SIZE 32
struct udp_packet
{
    u32 src_ip_;
    u16 src_port_;
    u16 len_;
    u8 payload_[1500];
};
struct udp_socket
{
    bool is_in_use_;
    bool is_reuseaddr_;
    bool has_peer_;
    u16 bound_port_;
    u32 peer_ip_;
    u16 peer_port_;
    u32 owner_uid_;
    u32 gen_;
    struct udp_packet queue_[UDP_QUEUE_SIZE];
    int head_;
    int tail_;
};
static struct udp_socket *udp_sockets__ = 0;
static u32 udp_next_gen__ = 1U;
// locked: caller must hold net_raw_lock__ ->
static u32 next_udp_gen__(void)
{
    u32 g = udp_next_gen__++;
    if (g == 0)
        g = udp_next_gen__++;
    return g;
}
static bool is_udp_owner(const struct udp_socket *sock)
{
    struct task *t = cur_task;
    if (!t || !t->is_ring3_ || t->euid_ == 0)
        return true;
    return sock->owner_uid_ == (u32)t->euid_;
}
// locked: caller must hold net_raw_lock__ ->
static bool is_udp_port_used__(u16 port)
{
    for (int i = 0; i < MAX_UDP_SOCKETS; i++)
    {
        if (udp_sockets__[i].is_in_use_ && udp_sockets__[i].bound_port_ == port)
            return true;
    }
    return false;
}
// locked: caller must hold net_raw_lock__ ->
static bool is_udp_port_conflict__(u16 port, bool want_reuse)
{
    for (int i = 0; i < MAX_UDP_SOCKETS; i++)
    {
        if (!udp_sockets__[i].is_in_use_ || udp_sockets__[i].bound_port_ != port)
            continue;
        if (!want_reuse || !udp_sockets__[i].is_reuseaddr_)
            return true;
    }
    return false;
}
void udp__init(void)
{
    irq_flags_t flags;
    net__lock(&flags);
    if (!udp_sockets__)
        udp_sockets__ = (struct udp_socket *)malloc_kern(sizeof(struct udp_socket) * MAX_UDP_SOCKETS);
    if (!udp_sockets__)
    {
        net__unlock(flags);
        return;
    }
    for (int i = 0; i < MAX_UDP_SOCKETS; i++)
        udp_sockets__[i].is_in_use_ = false;
    net__unlock(flags);
}
i64 udp__sys_bind(u16 port)
{
    if (!udp_sockets__)
        return -err_inval;
    struct task *t = cur_task;
    u32 caller_uid = t ? (u32)t->euid_ : 0;
    if (port > 0 && port < 1024 && t && t->is_ring3_ && t->euid_ != 0)
        return -err_acces;
    irq_flags_t flags;
    net__lock(&flags);
    if (port == 0)
    {
        for (int tries = 0; tries < 64; tries++)
        {
            u16 r = 0;
            csprng__fetch_bytes(&r, sizeof(r));
            u16 candidate = (u16)(49152 + (r % 16384));
            if (!is_udp_port_used__(candidate))
            {
                port = candidate;
                break;
            }
        }
        if (port == 0)
        {
            net__unlock(flags);
            return -err_addrinuse;
        }
    }
    else if (is_udp_port_used__(port))
    {
        net__unlock(flags);
        return -err_addrinuse;
    }
    int sock_idx = -1;
    for (int i = 0; i < MAX_UDP_SOCKETS; i++)
    {
        if (!udp_sockets__[i].is_in_use_)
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
    udp_sockets__[sock_idx].is_in_use_ = true;
    udp_sockets__[sock_idx].bound_port_ = port;
    udp_sockets__[sock_idx].owner_uid_ = caller_uid;
    udp_sockets__[sock_idx].head_ = 0;
    udp_sockets__[sock_idx].tail_ = 0;
    net__unlock(flags);
    return sock_idx;
}
i64 udp__sys_recv(i64 sock_idx, void *out_buf, u16 max_len, u32 *out_src_ip, u16 *out_src_port)
{
    if (!udp_sockets__ || sock_idx < 0 || sock_idx >= MAX_UDP_SOCKETS)
        return -err_badf;
    irq_flags_t flags;
    net__lock(&flags);
    if (!udp_sockets__[sock_idx].is_in_use_)
    {
        net__unlock(flags);
        return -err_badf;
    }
    if (!is_udp_owner(&udp_sockets__[sock_idx]))
    {
        net__unlock(flags);
        return -err_acces;
    }
    net__poll();
    struct udp_socket *sock = &udp_sockets__[sock_idx];
    if (!sock->is_in_use_ || sock->head_ == sock->tail_)
    {
        net__unlock(flags);
        return -err_again;
    }
    struct udp_packet *pkt = &sock->queue_[sock->head_];
    int len = pkt->len_;
    if (len > max_len)
        len = max_len;
    if (out_buf && len > 0)
        memcpy(out_buf, pkt->payload_, (usize)len);
    if (out_src_ip)
        *out_src_ip = pkt->src_ip_;
    if (out_src_port)
        *out_src_port = pkt->src_port_;
    sock->head_ = (sock->head_ + 1) % UDP_QUEUE_SIZE;
    net__unlock(flags);
    return len;
}
void udp__sys_close(i64 sock_idx)
{
    if (!udp_sockets__ || sock_idx < 0 || sock_idx >= MAX_UDP_SOCKETS)
        return;
    irq_flags_t flags;
    net__lock(&flags);
    if (udp_sockets__[sock_idx].is_in_use_ && is_udp_owner(&udp_sockets__[sock_idx]))
        udp_sockets__[sock_idx].is_in_use_ = false;
    net__unlock(flags);
}
static u16 udp__calc_cksum(u32 src_ip, u32 dest_ip, const void *pkt, u16 len)
{
    u32 sum = 0;
    sum += (src_ip >> 16) & 0xFFFFU;
    sum += src_ip & 0xFFFFU;
    sum += (dest_ip >> 16) & 0xFFFFU;
    sum += dest_ip & 0xFFFFU;
    sum += net__htons(IPV4_PROTO_UDP);
    sum += net__htons(len);
    const u16 *p = (const u16 *)pkt;
    int rem = (int)len;
    while (rem > 1)
    {
        sum += *p++;
        rem -= 2;
    }
    if (rem > 0)
        sum += *(const u8 *)p;
    while (sum >> 16)
        sum = (sum & 0xFFFFU) + (sum >> 16);
    return (u16)(~sum);
}
void udp__recv(const struct ipv4_hdr *ip, const void *payload, u16 len)
{
    if (!udp_sockets__)
        return;
    if (len < sizeof(struct udp_hdr))
        return;
    const struct udp_hdr *udp = (const struct udp_hdr *)payload;
    u16 dest_port = net__ntohs(udp->dest_port_);
    u16 udp_len = net__ntohs(udp->length_);
    if (udp_len < sizeof(struct udp_hdr) || udp_len > len)
        return;
    if (udp->checksum_ != 0 &&
        udp__calc_cksum(ip->src_ip_, ip->dest_ip_, payload, udp_len) != 0)
        return;
    u16 data_len = (u16)(udp_len - (u16)sizeof(struct udp_hdr));
    const u8 *data = (const u8 *)payload + sizeof(struct udp_hdr);
    u16 src_port = net__ntohs(udp->src_port_);
    if (dest_port == 68 && src_port == 67 && dhcp__rx_hook(data, data_len))
        return;
    irq_flags_t flags;
    net__lock(&flags);
    struct udp_socket *sock = 0;
    for (int i = 0; i < MAX_UDP_SOCKETS; i++)
    {
        if (udp_sockets__[i].is_in_use_ && udp_sockets__[i].bound_port_ == dest_port &&
            udp_sockets__[i].has_peer_ &&
            udp_sockets__[i].peer_ip_ == ip->src_ip_ &&
            udp_sockets__[i].peer_port_ == src_port)
        {
            sock = &udp_sockets__[i];
            break;
        }
    }
    if (!sock)
    {
        for (int i = 0; i < MAX_UDP_SOCKETS; i++)
        {
            if (udp_sockets__[i].is_in_use_ && udp_sockets__[i].bound_port_ == dest_port &&
                !udp_sockets__[i].has_peer_)
            {
                sock = &udp_sockets__[i];
                break;
            }
        }
    }
    if (sock)
    {
        int next_tail = (sock->tail_ + 1) % UDP_QUEUE_SIZE;
        if (next_tail != sock->head_)
        {
            struct udp_packet *pkt = &sock->queue_[sock->tail_];
            pkt->src_ip_ = ip->src_ip_;
            pkt->src_port_ = src_port;
            pkt->len_ = data_len > 1500 ? 1500 : data_len;
            if (pkt->len_ > 0)
                memcpy(pkt->payload_, data, pkt->len_);
            sock->tail_ = next_tail;
            net__unlock(flags);
            net__notify();
            return;
        }
    }
    net__unlock(flags);
}
i64 udp__sys_send(u32 dest_ip, u16 dest_port, u16 src_port, const void *buf, u16 len)
{
    struct task *t = cur_task;
    if (src_port > 0 && src_port < 1024 && t && t->is_ring3_ && t->euid_ != 0)
        return -err_acces;
    if (len > 1472)
        return -err_msgsize;
    udp__send(dest_ip, dest_port, src_port, buf, len);
    return len;
}
void udp__send(u32 dest_ip, u16 dest_port, u16 src_port, const void *data, u16 len)
{
    if ((!data && len > 0) || len > 1472)
        return;
    u16 total_len = (u16)(sizeof(struct udp_hdr) + len);
    u8 packet[1480];
    struct udp_hdr *udp = (struct udp_hdr *)packet;
    udp->src_port_ = net__htons(src_port);
    udp->dest_port_ = net__htons(dest_port);
    udp->length_ = net__htons(total_len);
    udp->checksum_ = 0;
    if (data && len > 0)
        memcpy(packet + sizeof(struct udp_hdr), data, len);
    u32 src_ip = ((dest_ip & 0xFFU) == 127U) ? dest_ip : net__fetch_ip();
    u16 sum = udp__calc_cksum(src_ip, dest_ip, packet, total_len);
    udp->checksum_ = sum ? sum : 0xFFFFU;
    ipv4__send(dest_ip, IPV4_PROTO_UDP, packet, total_len);
    if ((dest_ip & 0xFFU) == 127U)
        net__drain_loopback();
}
int udp__sock_bind_ex(int existing_idx, u32 existing_gen, u16 port, bool is_reuseaddr, u32 *out_gen)
{
    if (!udp_sockets__)
        return -err_inval;
    struct task *t = cur_task;
    u32 caller_uid = t ? (u32)t->euid_ : 0;
    if (port > 0 && port < 1024 && t && t->is_ring3_ && t->euid_ != 0)
        return -err_acces;
    irq_flags_t flags;
    net__lock(&flags);
    if (existing_idx >= 0 && existing_idx < MAX_UDP_SOCKETS && udp_sockets__[existing_idx].is_in_use_ && udp_sockets__[existing_idx].gen_ == existing_gen)
    {
        if (!is_udp_owner(&udp_sockets__[existing_idx]))
        {
            net__unlock(flags);
            return -err_acces;
        }
        if (port == 0 || udp_sockets__[existing_idx].bound_port_ == port)
        {
            udp_sockets__[existing_idx].is_reuseaddr_ = is_reuseaddr;
            if (out_gen)
                *out_gen = udp_sockets__[existing_idx].gen_;
            net__unlock(flags);
            return existing_idx;
        }
        if (is_udp_port_conflict__(port, is_reuseaddr))
        {
            net__unlock(flags);
            return -err_addrinuse;
        }
        udp_sockets__[existing_idx].bound_port_ = port;
        udp_sockets__[existing_idx].is_reuseaddr_ = is_reuseaddr;
        if (out_gen)
            *out_gen = udp_sockets__[existing_idx].gen_;
        net__unlock(flags);
        return existing_idx;
    }
    if (port == 0)
    {
        for (int tries = 0; tries < 128; tries++)
        {
            u16 r = 0;
            csprng__fetch_bytes(&r, sizeof(r));
            u16 candidate = (u16)(49152 + (r % 16384));
            if (!is_udp_port_used__(candidate))
            {
                port = candidate;
                break;
            }
        }
        if (port == 0)
        {
            net__unlock(flags);
            return -err_addrinuse;
        }
    }
    else if (is_udp_port_conflict__(port, is_reuseaddr))
    {
        net__unlock(flags);
        return -err_addrinuse;
    }
    int sock_idx = -1;
    for (int i = 0; i < MAX_UDP_SOCKETS; i++)
    {
        if (!udp_sockets__[i].is_in_use_)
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
    u32 gen = next_udp_gen__();
    udp_sockets__[sock_idx].is_in_use_ = true;
    udp_sockets__[sock_idx].is_reuseaddr_ = is_reuseaddr;
    udp_sockets__[sock_idx].has_peer_ = false;
    udp_sockets__[sock_idx].peer_ip_ = 0;
    udp_sockets__[sock_idx].peer_port_ = 0;
    udp_sockets__[sock_idx].bound_port_ = port;
    udp_sockets__[sock_idx].owner_uid_ = caller_uid;
    udp_sockets__[sock_idx].gen_ = gen;
    udp_sockets__[sock_idx].head_ = 0;
    udp_sockets__[sock_idx].tail_ = 0;
    if (out_gen)
        *out_gen = gen;
    net__unlock(flags);
    return sock_idx;
}
int udp__sock_bind(int existing_idx, u32 existing_gen, u16 port, u32 *out_gen)
{
    return udp__sock_bind_ex(existing_idx, existing_gen, port, false, out_gen);
}
void udp__sock_set_peer(int idx, u32 gen, u32 peer_ip, u16 peer_port)
{
    if (!udp_sockets__ || idx < 0 || idx >= MAX_UDP_SOCKETS)
        return;
    irq_flags_t flags;
    net__lock(&flags);
    if (udp_sockets__[idx].is_in_use_ && udp_sockets__[idx].gen_ == gen)
    {
        udp_sockets__[idx].has_peer_ = (peer_port != 0);
        udp_sockets__[idx].peer_ip_ = peer_ip;
        udp_sockets__[idx].peer_port_ = peer_port;
    }
    net__unlock(flags);
}
void udp__sock_set_reuse(int idx, u32 gen, bool is_reuseaddr)
{
    if (!udp_sockets__ || idx < 0 || idx >= MAX_UDP_SOCKETS)
        return;
    irq_flags_t flags;
    net__lock(&flags);
    if (udp_sockets__[idx].is_in_use_ && udp_sockets__[idx].gen_ == gen)
        udp_sockets__[idx].is_reuseaddr_ = is_reuseaddr;
    net__unlock(flags);
}
int udp__sock_recv_nb(int idx, u32 gen, void *out_buf, u16 max_len, u32 *out_src_ip, u16 *out_src_port, bool is_peek)
{
    if (!udp_sockets__ || idx < 0 || idx >= MAX_UDP_SOCKETS)
        return -err_badf;
    net__poll();
    irq_flags_t flags;
    net__lock(&flags);
    struct udp_socket *sock = &udp_sockets__[idx];
    if (!sock->is_in_use_ || sock->gen_ != gen)
    {
        net__unlock(flags);
        return -err_badf;
    }
    if (sock->head_ == sock->tail_)
    {
        net__unlock(flags);
        return -err_again;
    }
    struct udp_packet *pkt = &sock->queue_[sock->head_];
    int len = pkt->len_;
    if (len > max_len)
        len = max_len;
    if (out_buf && len > 0)
        memcpy(out_buf, pkt->payload_, (usize)len);
    if (out_src_ip)
        *out_src_ip = pkt->src_ip_;
    if (out_src_port)
        *out_src_port = pkt->src_port_;
    if (!is_peek)
        sock->head_ = (sock->head_ + 1) % UDP_QUEUE_SIZE;
    net__unlock(flags);
    return len;
}
int udp__sock_poll_state(int idx, u32 gen)
{
    if (!udp_sockets__ || idx < 0 || idx >= MAX_UDP_SOCKETS)
        return 0x008;
    net__poll();
    irq_flags_t flags;
    net__lock(&flags);
    int ev = 0x004;
    if (udp_sockets__[idx].is_in_use_ && udp_sockets__[idx].gen_ == gen && udp_sockets__[idx].head_ != udp_sockets__[idx].tail_)
        ev |= 0x001;
    net__unlock(flags);
    return ev;
}
void udp__sock_close(int idx, u32 gen)
{
    if (!udp_sockets__ || idx < 0 || idx >= MAX_UDP_SOCKETS)
        return;
    irq_flags_t flags;
    net__lock(&flags);
    if (udp_sockets__[idx].is_in_use_ && udp_sockets__[idx].gen_ == gen)
    {
        udp_sockets__[idx].is_in_use_ = false;
        udp_sockets__[idx].gen_ = 0;
    }
    net__unlock(flags);
}
u16 udp__sock_fetch_port(int idx, u32 gen)
{
    if (!udp_sockets__ || idx < 0 || idx >= MAX_UDP_SOCKETS)
        return 0;
    irq_flags_t flags;
    net__lock(&flags);
    u16 p = (udp_sockets__[idx].is_in_use_ && udp_sockets__[idx].gen_ == gen) ? udp_sockets__[idx].bound_port_ : 0;
    net__unlock(flags);
    return p;
}
int udp__sock_rx_avail(int idx, u32 gen)
{
    if (!udp_sockets__ || idx < 0 || idx >= MAX_UDP_SOCKETS)
        return 0;
    irq_flags_t flags;
    net__lock(&flags);
    int bytes = 0;
    if (udp_sockets__[idx].is_in_use_ && udp_sockets__[idx].gen_ == gen && udp_sockets__[idx].head_ != udp_sockets__[idx].tail_)
        bytes = udp_sockets__[idx].queue_[udp_sockets__[idx].head_].len_;
    net__unlock(flags);
    return bytes;
}

// end