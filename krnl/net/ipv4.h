// ipv4.h
// last updated: 23/12/2026
#pragma once
#include "types.h"
struct ipv4_hdr
{
    u8 ihl_ : 4;
    u8 version_ : 4;
    u8 tos_;
    u16 len_;
    u16 id_;
    u16 frag_offset_;
    u8 ttl_;
    u8 protocol_;
    u16 checksum_;
    u32 src_ip_;
    u32 dest_ip_;
} __attribute__((packed));
#define IPV4_PROTO_ICMP 1
#define IPV4_PROTO_TCP 6
#define IPV4_PROTO_UDP 17
u32 net__cksum_part(u32 sum, const void *data, int len);
u16 net__cksum_fold(u32 sum);
u16 net__cksum(const void *data, int len);
void ipv4__recv(const void *payload, u16 len, bool is_loopback);
void ipv4__send(u32 target_ip, u8 proto, const void *payload, u16 payload_len);

// end