// net.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_IP4(a, b, c, d) ((u32)(u8)(a) | ((u32)(u8)(b) << 8) | ((u32)(u8)(c) << 16) | ((u32)(u8)(d) << 24))
    typedef struct tin_net_addr
    {
        usize size_;
        u32 ip_;
        u16 port_;
        u16 pad_;
    } tin_net_addr;
    tin_status tin_net_tcp_listen(const tin_net_addr *addr, u32 flags, tin_handle *out_h);
    tin_status tin_net_tcp_accept(tin_handle listen_h, tin_net_addr *out_peer, u32 flags, tin_handle *out_h);
    tin_status tin_net_tcp_connect(const tin_net_addr *addr, u32 flags, tin_handle *out_h);
    tin_status tin_net_udp_open(const tin_net_addr *bind_addr, u32 flags, tin_handle *out_h);
    tin_status tin_net_udp_sendto(tin_handle sock, const tin_net_addr *dest, const void *buf, usize len, u32 flags, usize *out_n);
    tin_status tin_net_udp_recvfrom(tin_handle sock, void *buf, usize cap, u32 flags, tin_net_addr *out_src, usize *out_n);
#ifdef __cplusplus
}
#endif

// end