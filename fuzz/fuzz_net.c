// fuzz_net.c
// last updated: 16/12/2026
#include "fuzz_common.h"
#include "net/arp.h"
#include "net/dhcp.h"
#include "net/icmp.h"
#include "net/ipv4.h"
#include "net/net.h"
#include "net/tcp/tcp_internal.h"
#include "net/udp.h"
#include <stdint.h>
#include <string.h>
static int net_init_done__ = 0;
static int listen_sock__ = -1;
static void fz_net_init(void)
{
    if (net_init_done__)
        return;
    net_init_done__ = 1;
    net__set_ip(IP4(10, 0, 2, 15));
    net__set_subnet(IP4(255, 255, 255, 0));
    net__set_gw(IP4(10, 0, 2, 2));
    net__set_dns(IP4(10, 0, 2, 3));
    udp__init();
    tcp__init();
    listen_sock__ = tcp__sock_listen(8080, 0);
    udp__sys_bind(5353);
}
static void fz_patch_cksums(u8 *pkt, size_t len)
{
    if (len < sizeof(struct ipv4_hdr))
        return;
    struct ipv4_hdr *ip = (struct ipv4_hdr *)pkt;
    ip->version_ = 4;
    int ihl = (int)ip->ihl_ * 4;
    if (ihl < (int)sizeof(struct ipv4_hdr) || (size_t)ihl > len)
    {
        ip->ihl_ = 5;
        ihl = 20;
    }
    ip->len_ = net__htons((u16)len);
    ip->frag_offset_ = 0;
    ip->dest_ip_ = IP4(10, 0, 2, 15);
    ip->checksum_ = 0;
    ip->checksum_ = net__cksum(ip, ihl);
    size_t plen = len - (size_t)ihl;
    u8 *payload = pkt + ihl;
    if (ip->protocol_ == IPV4_PROTO_ICMP && plen >= sizeof(struct icmp_hdr))
    {
        struct icmp_hdr *icmp = (struct icmp_hdr *)payload;
        icmp->checksum_ = 0;
        icmp->checksum_ = net__cksum(icmp, (int)plen);
    }
    else if (ip->protocol_ == IPV4_PROTO_UDP && plen >= sizeof(struct udp_hdr))
    {
        struct udp_hdr *udp = (struct udp_hdr *)payload;
        udp->length_ = net__htons((u16)plen);
        udp->checksum_ = 0;
    }
    else if (ip->protocol_ == IPV4_PROTO_TCP && plen >= sizeof(struct tcp_hdr) && plen <= 1480)
    {
        struct tcp_hdr *tcp = (struct tcp_hdr *)payload;
        tcp->dest_port_ = net__htons(8080);
        tcp->checksum_ = 0;
        u8 tmp[sizeof(struct tcp_pseudo_hdr) + 1480];
        struct tcp_pseudo_hdr *ph = (struct tcp_pseudo_hdr *)tmp;
        ph->src_ip_ = ip->src_ip_;
        ph->dest_ip_ = ip->dest_ip_;
        ph->zeros_ = 0;
        ph->proto_ = IPV4_PROTO_TCP;
        ph->tcp_len_ = net__htons((u16)plen);
        memcpy(tmp + sizeof(struct tcp_pseudo_hdr), payload, plen);
        tcp->checksum_ = net__cksum(tmp, (int)(sizeof(struct tcp_pseudo_hdr) + plen));
    }
}
static void fz_recycle_tcp_sockets(void)
{
    if (!tcp_sockets__)
        return;
    irq_flags_t flags;
    net__lock(&flags);
    int used = 0;
    for (int i = 0; i < MAX_TCP_SOCKETS; i++)
    {
        if (tcp_sockets__[i].is_in_use_)
            used++;
    }
    if (used >= MAX_TCP_SOCKETS - 4)
    {
        for (int i = 0; i < MAX_TCP_SOCKETS; i++)
        {
            if (i != listen_sock__)
            {
                tcp_sockets__[i].is_in_use_ = false;
                tcp_sockets__[i].state_ = _tcp_closed;
            }
        }
    }
    net__unlock(flags);
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_net", size);
    fz_net_init();
    if (size < 2 || size > 1500)
        return 0;
    uint8_t mode = data[0] % 4U;
    u8 pkt[1500];
    size_t plen = size - 1;
    memcpy(pkt, data + 1, plen);
    if (mode == 0)
    {
        ipv4__recv(pkt, (u16)plen, (data[0] & 0x10U) != 0);
    }
    else if (mode == 1)
    {
        fz_patch_cksums(pkt, plen);
        ipv4__recv(pkt, (u16)plen, false);
    }
    else if (mode == 2)
    {
        arp__recv(pkt, (u16)plen);
    }
    else
    {
        dhcp__rx_hook(pkt, (u16)plen);
    }
    fz_recycle_tcp_sockets();
    return 0;
}

// end