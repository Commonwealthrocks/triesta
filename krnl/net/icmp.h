// icmp.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#include "net/ipv4.h"
struct icmp_hdr
{
    u8 type_;
    u8 code_;
    u16 checksum_;
    u16 identifier_;
    u16 sequence_;
} __attribute__((packed));
void icmp__recv(const struct ipv4_hdr *ip, const void *payload, u16 len);
int icmp__send_echo_req(u32 target_ip, u16 seq, u32 *out_time_ms);

// end