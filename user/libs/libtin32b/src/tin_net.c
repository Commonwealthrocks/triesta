// tin_net.c
// last updated: 20/11/2026
#include <triesta/net.h>
#include <triesta/raw.h>
#include "tin_abi_req.h"
tin_status tin_net_tcp_listen(const tin_net_addr *addr, u32 flags, tin_handle *out_h)
{
    if (!addr || !out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    struct tin_net_listen_req req;
    req.size_ = sizeof(req);
    req.addr_ = addr;
    req.flags_ = flags;
    req.out_h_ = out_h;
    return (tin_status)tin_raw_call1(SYS_TIN_NET_TCP_LISTEN, (i64)&req);
}
tin_status tin_net_tcp_accept(tin_handle listen_h, tin_net_addr *out_peer, u32 flags, tin_handle *out_h)
{
    if (!out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    if (out_peer)
        out_peer->size_ = sizeof(*out_peer);
    struct tin_net_accept_req req;
    req.size_ = sizeof(req);
    req.listen_h_ = listen_h;
    req.out_peer_ = out_peer;
    req.flags_ = flags;
    req.out_h_ = out_h;
    return (tin_status)tin_raw_call1(SYS_TIN_NET_TCP_ACCEPT, (i64)&req);
}
tin_status tin_net_tcp_connect(const tin_net_addr *addr, u32 flags, tin_handle *out_h)
{
    if (!addr || !out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    struct tin_net_connect_req req;
    req.size_ = sizeof(req);
    req.addr_ = addr;
    req.flags_ = flags;
    req.out_h_ = out_h;
    return (tin_status)tin_raw_call1(SYS_TIN_NET_TCP_CONNECT, (i64)&req);
}
tin_status tin_net_udp_open(const tin_net_addr *bind_addr, u32 flags, tin_handle *out_h)
{
    if (!out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    struct tin_net_udp_open_req req;
    req.size_ = sizeof(req);
    req.bind_addr_ = bind_addr;
    req.flags_ = flags;
    req.out_h_ = out_h;
    return (tin_status)tin_raw_call1(SYS_TIN_NET_UDP_OPEN, (i64)&req);
}
tin_status tin_net_udp_sendto(tin_handle sock, const tin_net_addr *dest, const void *buf, usize len, u32 flags, usize *out_n)
{
    if (!dest || (len > 0 && !buf) || !out_n)
        return -err_fault;
    struct tin_net_dgram_req req;
    req.size_ = sizeof(req);
    req.sock_ = sock;
    req.addr_size_ = sizeof(*dest);
    req.ip_ = dest->ip_;
    req.port_ = dest->port_;
    req.pad_ = 0;
    req.buf_ = (void *)buf;
    req.len_ = len;
    req.out_n_ = out_n;
    req.flags_ = flags;
    return (tin_status)tin_raw_call1(SYS_TIN_NET_UDP_SENDTO, (i64)&req);
}
tin_status tin_net_udp_recvfrom(tin_handle sock, void *buf, usize cap, u32 flags, tin_net_addr *out_src, usize *out_n)
{
    if ((cap > 0 && !buf) || !out_n)
        return -err_fault;
    struct tin_net_dgram_req req;
    req.size_ = sizeof(req);
    req.sock_ = sock;
    req.addr_size_ = sizeof(tin_net_addr);
    req.ip_ = 0;
    req.port_ = 0;
    req.pad_ = 0;
    req.buf_ = buf;
    req.len_ = cap;
    req.out_n_ = out_n;
    req.flags_ = flags;
    tin_status rc = (tin_status)tin_raw_call1(SYS_TIN_NET_UDP_RECVFROM, (i64)&req);
    if (rc == 0 && out_src)
    {
        out_src->size_ = sizeof(*out_src);
        out_src->ip_ = req.ip_;
        out_src->port_ = req.port_;
        out_src->pad_ = 0;
    }
    return rc;
}

// end