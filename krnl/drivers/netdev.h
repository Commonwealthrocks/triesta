// netdev.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
typedef int (*net_send_fn)(void *ctx, const void *data, u16 len);
typedef int (*net_poll_fn)(void *ctx, void *out_buf, usize out_cap);
typedef bool (*net_link_fn)(void *ctx);
struct net_dev
{
    bool is_used_;
    char name_[16];
    char desc_[48];
    u8 mac_[6];
    net_send_fn send_fn_;
    net_poll_fn poll_fn_;
    net_link_fn link_fn_;
    void *ctx_;
};
void netdev__init(void);
int netdev__register(const char *name, const char *desc, const u8 mac[6], net_send_fn send_fn, net_poll_fn poll_fn, net_link_fn link_fn, void *ctx);
const struct net_dev *netdev__fetch_active(void);
int netdev__fetch_mac(u8 *out_mac);
int netdev__send_pkt(const void *data, u16 len);
int netdev__poll_pkt(void *out_buf, usize out_cap);
bool netdev__is_link_up(void);

// end