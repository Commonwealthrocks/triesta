// icmp.c
// last updated: 18/11/2026
#include "icmp.h"
#include "net.h"
#include "posix/errno.h"
#include "dlib/string.h"
extern volatile u64 timer_ticks__;
static volatile u32 icmp_reply_target__ = 0;
static volatile u16 icmp_reply_seq__ = 0;
static volatile bool is_icmp_reply_rx__ = false;
void icmp__recv(const struct ipv4_hdr *ip, const void *payload, u16 len)
{
    if (len < sizeof(struct icmp_hdr))
        return;
    if (net__cksum(payload, (int)len) != 0)
        return;
    const struct icmp_hdr *icmp = (const struct icmp_hdr *)payload;
    if (icmp->type_ == 0 && ip->src_ip_ == icmp_reply_target__ &&
        icmp->identifier_ == net__htons(0x1234) &&
        icmp->sequence_ == net__htons(icmp_reply_seq__))
        is_icmp_reply_rx__ = true;
}
int icmp__send_echo_req(u32 target_ip, u16 seq, u32 *out_time_ms)
{
    struct icmp_hdr icmp;
    icmp.type_ = 8;
    icmp.code_ = 0;
    icmp.identifier_ = net__htons(0x1234);
    icmp.sequence_ = net__htons(seq);
    icmp.checksum_ = 0;
    u8 icmp_packet[sizeof(struct icmp_hdr) + 32];
    memcpy(icmp_packet, &icmp, sizeof(struct icmp_hdr));
    for (int i = 0; i < 32; i++)
        icmp_packet[sizeof(struct icmp_hdr) + i] = (u8)('A' + (i % 26));
    ((struct icmp_hdr *)icmp_packet)->checksum_ = net__cksum(icmp_packet, (int)sizeof(icmp_packet));
    irq_flags_t flags;
    net__lock(&flags);
    icmp_reply_target__ = target_ip;
    icmp_reply_seq__ = seq;
    is_icmp_reply_rx__ = false;
    u64 start_time = timer_ticks__;
    ipv4__send(target_ip, IPV4_PROTO_ICMP, icmp_packet, (u16)sizeof(icmp_packet));
    u32 timeout = 5000000;
    while (!is_icmp_reply_rx__ && timeout > 0)
    {
        net__poll();
        timeout--;
    }
    bool is_ok = is_icmp_reply_rx__;
    net__unlock(flags);
    if (is_ok)
    {
        if (out_time_ms)
            *out_time_ms = (u32)((timer_ticks__ - start_time) * 10ULL);
        return 0;
    }
    return -err_timedout;
}

// end