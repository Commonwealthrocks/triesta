// arp.c
// last updated: 26/12/2026
#include "arp.h"
#include "net.h"
#include "core/task.h"
#include "posix/errno.h"
#include "drivers/netdev.h"
#include "dlib/string.h"
#define ARP_CACHE_SIZE 128
struct arp_entry
{
    u32 ip_;
    u8 mac_[6];
    bool is_valid_;
    bool is_static_;
};
static struct arp_entry arp_cache__[ARP_CACHE_SIZE];
static u32 arp_pending_ip__ = 0;
// locked: caller must hold net_raw_lock__ ->
static void add_arp_cache__(u32 ip, const u8 *mac, bool is_static)
{
    for (int i = 0; i < ARP_CACHE_SIZE; i++)
    {
        if (arp_cache__[i].is_valid_ && arp_cache__[i].ip_ == ip)
        {
            if (arp_cache__[i].is_static_ && !is_static)
                return;
            memcpy(arp_cache__[i].mac_, mac, 6);
            if (is_static)
                arp_cache__[i].is_static_ = true;
            return;
        }
    }
    for (int i = 0; i < ARP_CACHE_SIZE; i++)
    {
        if (!arp_cache__[i].is_valid_)
        {
            arp_cache__[i].ip_ = ip;
            memcpy(arp_cache__[i].mac_, mac, 6);
            arp_cache__[i].is_valid_ = true;
            arp_cache__[i].is_static_ = is_static;
            return;
        }
    }
    for (int i = 0; i < ARP_CACHE_SIZE; i++)
    {
        if (!arp_cache__[i].is_static_)
        {
            arp_cache__[i].ip_ = ip;
            memcpy(arp_cache__[i].mac_, mac, 6);
            arp_cache__[i].is_valid_ = true;
            arp_cache__[i].is_static_ = is_static;
            return;
        }
    }
}
// locked: caller must hold net_raw_lock__ ->
static bool grp_arp_cache__(u32 ip, u8 *out_mac)
{
    for (int i = 0; i < ARP_CACHE_SIZE; i++)
    {
        if (arp_cache__[i].is_valid_ && arp_cache__[i].ip_ == ip)
        {
            memcpy(out_mac, arp_cache__[i].mac_, 6);
            return true;
        }
    }
    return false;
}
void arp__init(void)
{
    for (int i = 0; i < ARP_CACHE_SIZE; i++)
    {
        arp_cache__[i].is_valid_ = false;
        arp_cache__[i].is_static_ = false;
    }
    u8 gw_mac[6] = {0x52, 0x55, 0x0A, 0x00, 0x02, 0x02};
    add_arp_cache__(IP4(10, 0, 2, 2), gw_mac, true);
    u8 dns_mac[6] = {0x52, 0x55, 0x0A, 0x00, 0x02, 0x03};
    add_arp_cache__(IP4(10, 0, 2, 3), dns_mac, true);
}
void arp__recv(const void *payload, u16 len)
{
    if (len < sizeof(struct arp_hdr))
        return;
    const struct arp_hdr *hdr = (const struct arp_hdr *)payload;
    if (net__ntohs(hdr->hw_type_) != 1 || net__ntohs(hdr->proto_type_) != ETH_TYPE_IPV4)
        return;
    if (hdr->hw_len_ != 6 || hdr->proto_len_ != 4)
        return;
    irq_flags_t flags;
    net__lock(&flags);
    u16 op = net__ntohs(hdr->opcode_);
    if (op == 2)
    {
        if (hdr->sender_ip_ != 0 && hdr->sender_ip_ != 0xFFFFFFFFU && hdr->sender_ip_ == arp_pending_ip__)
            add_arp_cache__(hdr->sender_ip_, hdr->sender_mac_, false);
    }
    else if (op == 1 && hdr->target_ip_ == net__fetch_ip() && hdr->sender_ip_ != 0 && hdr->sender_ip_ != 0xFFFFFFFFU)
    {
        struct arp_hdr reply;
        reply.hw_type_ = net__htons(1);
        reply.proto_type_ = net__htons(ETH_TYPE_IPV4);
        reply.hw_len_ = 6;
        reply.proto_len_ = 4;
        reply.opcode_ = net__htons(2);
        netdev__fetch_mac(reply.sender_mac_);
        reply.sender_ip_ = net__fetch_ip();
        memcpy(reply.target_mac_, hdr->sender_mac_, 6);
        reply.target_ip_ = hdr->sender_ip_;
        net__send_eth(hdr->sender_mac_, ETH_TYPE_ARP, &reply, sizeof(reply));
    }
    net__unlock(flags);
}
int arp__resolve(u32 target_ip, u8 *out_mac)
{
    bool was_locked = net__is_locked_by_me();
    irq_flags_t flags;
    net__lock(&flags);
    if (grp_arp_cache__(target_ip, out_mac))
    {
        net__unlock(flags);
        return 0;
    }
    struct arp_hdr req;
    req.hw_type_ = net__htons(1);
    req.proto_type_ = net__htons(ETH_TYPE_IPV4);
    req.hw_len_ = 6;
    req.proto_len_ = 4;
    req.opcode_ = net__htons(1);
    netdev__fetch_mac(req.sender_mac_);
    req.sender_ip_ = net__fetch_ip();
    memset(req.target_mac_, 0, 6);
    req.target_ip_ = target_ip;
    u8 bcast_mac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    arp_pending_ip__ = target_ip;
    net__send_eth(bcast_mac, ETH_TYPE_ARP, &req, sizeof(req));
    net__unlock(flags);
    if (was_locked)
        return -err_again;
    for (int tries = 0; tries < 250; tries++)
    {
        net__poll();
        net__lock(&flags);
        if (grp_arp_cache__(target_ip, out_mac))
        {
            arp_pending_ip__ = 0;
            net__unlock(flags);
            return 0;
        }
        net__unlock(flags);
        if (cur_task)
            task__yield();
        else
        {
            for (volatile int d = 0; d < 200; d++)
                __asm__ volatile("pause");
        }
    }
    net__lock(&flags);
    arp_pending_ip__ = 0;
    net__unlock(flags);
    return -err_timedout;
}

// end