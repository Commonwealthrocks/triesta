// e1000.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
struct e1000_rx_desc
{
    u64 addr_;
    u16 len_;
    u16 cksum_;
    volatile u8 status_;
    u8 errs_;
    u16 special_;
} __attribute__((packed));
struct e1000_tx_desc
{
    u64 addr_;
    u16 len_;
    u8 cso_;
    u8 cmd_;
    volatile u8 status_;
    u8 css_;
    u16 special_;
} __attribute__((packed));
void e1000__init_dev(u8 bus, u8 slot, u8 func);
int e1000__fetch_mac(u8 *out_mac);
int e1000__send_pkt(const void *data, u16 len);
int e1000__poll_pkt(void *buf, usize out_cap);

// end