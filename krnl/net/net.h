// net.h
// last updated: 23/12/2026
#pragma once
#include "types.h"
#include "core/lock.h"
u16 net__htons(u16 v);
u16 net__ntohs(u16 v);
u32 net__htonl(u32 v);
u32 net__ntohl(u32 v);
#define IP4(a, b, c, d) (((u32)(d) << 24) | ((u32)(c) << 16) | ((u32)(b) << 8) | (u32)(a))
struct eth_hdr
{
    u8 dest_[6];
    u8 src_[6];
    u16 type_;
} __attribute__((packed));
#define ETH_TYPE_ARP 0x0806
#define ETH_TYPE_IPV4 0x0800
void net__init_stack(void);
bool net__dhcp_acquire(void);
void net__init(void);
void net__poll(void);
void net__poll_try(void);
void net__drain_loopback(void);
void net__notify(void);
u64 net__fetch_gen(void);
void net__wait_gen(u64 seen_gen, bool has_timeout, u64 wake_tick);
void net__loopback_enq(const void *ipv4_pkt, u16 len);
void net__send_eth(const u8 *dest_mac, u16 type, const void *payload, u16 payload_len);
void net__lock(irq_flags_t *out_flags);
bool net__try_lock(irq_flags_t *out_flags);
bool net__is_locked_by_me(void);
void net__unlock(irq_flags_t saved_flags);
u32 net__fetch_ip(void);
u32 net__fetch_subnet(void);
u32 net__fetch_gw(void);
u32 net__fetch_dns(void);
void net__set_ip(u32 ip);
void net__set_subnet(u32 subnet);
void net__set_gw(u32 gw);
void net__set_dns(u32 dns);

// end