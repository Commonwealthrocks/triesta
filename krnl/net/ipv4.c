// ipv4.c
// last updated: 23/12/2026
#include "ipv4.h"
#include "net.h"
#include "arp.h"
#include "icmp.h"
#include "udp.h"
#include "tcp.h"
#include "drivers/netdev.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "drivers/terminal.h"
static u16 ipv4_next_id__ = 1;
u32 net__cksum_part(u32 sum, const void *data, int len)
{
    const u16 *p = (const u16 *)data;
    while (len > 1)
    {
        sum += *p++;
        len -= 2;
    }
    if (len > 0)
        sum += *(const u8 *)p;
    return sum;
}
u16 net__cksum_fold(u32 sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFFU) + (sum >> 16);
    return (u16)(~sum);
}
u16 net__cksum(const void *data, int len)
{
    return net__cksum_fold(net__cksum_part(0U, data, len));
}
void ipv4__recv(const void *payload, u16 len, bool is_loopback)
{
    if (len < sizeof(struct ipv4_hdr))
        return;
    const struct ipv4_hdr *ip = (const struct ipv4_hdr *)payload;
    if (ip->version_ != 4)
        return;
    int hdr_len = (int)ip->ihl_ * 4;
    if (hdr_len < (int)sizeof(struct ipv4_hdr) || hdr_len > (int)len)
        return;
    if (net__cksum(ip, hdr_len) != 0)
        return;
    u16 frag = net__ntohs(ip->frag_offset_);
    if ((frag & 0x3FFFU) != 0)
        return;
    u16 total_len = net__ntohs(ip->len_);
    if (total_len < (u16)hdr_len || total_len > len)
        return;
    if (!is_loopback && ((ip->dest_ip_ & 0xFFU) == 127U || (ip->src_ip_ & 0xFFU) == 127U))
        return;
    u32 my_ip = net__fetch_ip();
    u32 my_mask = net__fetch_subnet();
    u32 bcast = (my_ip != 0 && my_mask != 0) ? (my_ip | ~my_mask) : 0xFFFFFFFFU;
    bool is_dst_ok = (ip->dest_ip_ == 0xFFFFFFFFU) || (my_ip != 0 && (ip->dest_ip_ == my_ip || ip->dest_ip_ == bcast)) || (is_loopback && (ip->dest_ip_ & 0xFFU) == 127U && (ip->src_ip_ & 0xFFU) == 127U) || (my_ip == 0 && ip->protocol_ == IPV4_PROTO_UDP);
    if (!is_dst_ok)
        return;
    const void *ip_payload = (const u8 *)payload + hdr_len;
    u16 ip_payload_len = (u16)(total_len - (u16)hdr_len);
    if (ip->protocol_ == IPV4_PROTO_ICMP)
        icmp__recv(ip, ip_payload, ip_payload_len);
    else if (ip->protocol_ == IPV4_PROTO_UDP)
        udp__recv(ip, ip_payload, ip_payload_len);
    else if (ip->protocol_ == IPV4_PROTO_TCP)
        tcp__recv(ip, ip_payload, ip_payload_len);
}
void ipv4__send(u32 target_ip, u8 proto, const void *payload, u16 payload_len)
{
    if ((!payload && payload_len > 0) || payload_len > 1480)
        return;
    u8 target_mac[6];
    u32 my_ip = net__fetch_ip();
    u32 my_netmask = net__fetch_subnet();
    u32 gw_ip = net__fetch_gw();
    bool is_loopback = ((target_ip & 0xFFU) == 127U) || (my_ip != 0 && target_ip == my_ip);
    if (!is_loopback)
    {
        u32 arp_target = target_ip;
        if (target_ip == IP4(255, 255, 255, 255))
            memset(target_mac, 0xFF, 6);
        else
        {
            if ((target_ip & my_netmask) != (my_ip & my_netmask))
                arp_target = gw_ip;
            if (arp__resolve(arp_target, target_mac) != 0)
                return;
        }
    }
    u16 total_len = (u16)(sizeof(struct ipv4_hdr) + payload_len);
    u16 frame_len = (u16)(sizeof(struct eth_hdr) + total_len);
    if (frame_len < 60)
        frame_len = 60;
    u8 frame[1536];
    u8 *packet = frame + sizeof(struct eth_hdr);
    irq_flags_t flags;
    net__lock(&flags);
    struct ipv4_hdr *ip = (struct ipv4_hdr *)packet;
    ip->ihl_ = 5;
    ip->version_ = 4;
    ip->tos_ = 0;
    ip->len_ = net__htons(total_len);
    ip->id_ = net__htons(ipv4_next_id__++);
    ip->frag_offset_ = net__htons(0x4000);
    ip->ttl_ = 64;
    ip->protocol_ = proto;
    ip->checksum_ = 0;
    ip->src_ip_ = ((target_ip & 0xFFU) == 127U) ? target_ip : my_ip;
    ip->dest_ip_ = target_ip;
    ip->checksum_ = net__cksum(ip, (int)sizeof(struct ipv4_hdr));
    if (payload && payload_len > 0)
        memcpy(packet + sizeof(struct ipv4_hdr), payload, payload_len);
    if (is_loopback)
    {
        net__loopback_enq(packet, total_len);
    }
    else
    {
        struct eth_hdr *eh = (struct eth_hdr *)frame;
        for (int i = 0; i < 6; i++)
            eh->dest_[i] = target_mac[i];
        netdev__fetch_mac(eh->src_);
        eh->type_ = net__htons(ETH_TYPE_IPV4);
        u16 used = (u16)(sizeof(struct eth_hdr) + total_len);
        if (frame_len > used)
            memset(frame + used, 0, frame_len - used);
        netdev__send_pkt(frame, frame_len);
    }
    net__unlock(flags);
}

// end