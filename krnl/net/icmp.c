// icmp.c
// last updated: 22/12/2026
#include "icmp.h"
#include "net.h"
#include "core/task.h"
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
        __atomic_store_n(&is_icmp_reply_rx__, true, __ATOMIC_RELEASE);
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
    net__unlock(flags);
    ipv4__send(target_ip, IPV4_PROTO_ICMP, icmp_packet, (u16)sizeof(icmp_packet));
    while (!__atomic_load_n(&is_icmp_reply_rx__, __ATOMIC_ACQUIRE) && (timer_ticks__ - start_time) < 750ULL)
    {
        net__poll();
        if (cur_task)
        {
            if (task__pending_unblocked(cur_task))
                return -err_intr;
            task__yield();
        }
        else
        {
            for (volatile int d = 0; d < 200; d++)
                __asm__ volatile("pause");
        }
    }
    bool is_ok = __atomic_load_n(&is_icmp_reply_rx__, __ATOMIC_ACQUIRE);
    if (is_ok)
    {
        if (out_time_ms)
            *out_time_ms = (u32)((timer_ticks__ - start_time) * 4ULL);
        return 0;
    }
    return -err_timedout;
}

// end