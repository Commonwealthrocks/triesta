// arp.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
struct arp_hdr
{
    u16 hw_type_;
    u16 proto_type_;
    u8 hw_len_;
    u8 proto_len_;
    u16 opcode_;
    u8 sender_mac_[6];
    u32 sender_ip_;
    u8 target_mac_[6];
    u32 target_ip_;
} __attribute__((packed));
void arp__init(void);
void arp__recv(const void *payload, u16 len);
int arp__resolve(u32 target_ip, u8 *out_mac);

// end