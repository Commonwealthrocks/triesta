// xhci.h
// last updated: 26/11/2026
#pragma once
#include "types.h"
struct xhci_dev_summary
{
    u8 ctrl_idx_;
    u8 slot_id_;
    u8 port_;
    u8 speed_;
    bool is_kbd_;
    bool is_msc_;
    u64 sectors_;
    u32 sect_sz_;
};
void xhci__init_dev(u8 bus, u8 slot, u8 func);
void xhci__poll(void);
int xhci__fetch_info(int *out_ctrl_cnt, struct xhci_dev_summary *out_devs, int max_devs);

// end