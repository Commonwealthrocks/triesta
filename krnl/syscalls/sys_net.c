// sys_net.c
// last updated: 13/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "drivers/netdev.h"
#include "net/net.h"
#include "net/tcp.h"
#include "net/udp.h"
struct sys_udp_recv_args
{
    i64 sock_idx_;
    void *buf_;
    u16 max_len_;
    u32 *src_ip_;
    u16 *src_port_;
};
struct sys_udp_send_args
{
    u32 dest_ip_;
    u16 dest_port_;
    u16 src_port_;
    const void *buf_;
    u16 len_;
};
u64 sys_netinfo_handler(u64 mac_ptr, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    u8 *mac = (u8 *)mac_ptr;
    if (!mac)
        return (u64)-err_fault;
    u8 kmac[6] = {0};
    int res = netdev__fetch_mac(kmac);
    if (res == 1 && uaccess__to_user(mac, kmac, 6) != 0)
        return (u64)-err_fault;
    return res == 1 ? 0ULL : (u64)-err_nodev;
}
u64 sys_tcp_connect_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (arg2 > 0xFFFFULL)
        return (u64)-err_inval;
    return (u64)tcp__sys_connect((u32)arg1, (u16)arg2);
}
u64 sys_tcp_send_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (arg3 == 0)
        return (u64)tcp__sys_send((i64)arg1, 0, 0);
    if (arg3 > 65535ULL)
        arg3 = 65535ULL;
    u16 len = (u16)arg3;
    u8 kbuf[2048];
    u16 chunk = len < sizeof(kbuf) ? len : (u16)sizeof(kbuf);
    if (!arg2 || uaccess__from_user(kbuf, (const void *)arg2, chunk) != 0)
        return (u64)-err_fault;
    return (u64)tcp__sys_send((i64)arg1, kbuf, chunk);
}
u64 sys_tcp_recv_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (arg3 == 0)
        return 0;
    if (arg3 > 65535ULL)
        arg3 = 65535ULL;
    u16 max_len = (u16)arg3;
    if (!arg2)
        return (u64)-err_fault;
    u8 kbuf[2048];
    u16 chunk = max_len < sizeof(kbuf) ? max_len : (u16)sizeof(kbuf);
    i64 got = tcp__sys_recv((i64)arg1, kbuf, chunk);
    if (got > 0 && uaccess__to_user((void *)arg2, kbuf, (u64)got) != 0)
        return (u64)-err_fault;
    return (u64)got;
}
u64 sys_tcp_close_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    return (u64)tcp__sys_close((i64)arg1);
}
u64 sys_tcp_status_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    return (u64)tcp__sys_status((i64)arg1);
}
u64 sys_tcp_data_available_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    return (u64)tcp__sys_rx_avail((i64)arg1);
}
u64 sys_tcp_listen_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (arg1 > 0xFFFFULL)
        return (u64)-err_inval;
    return (u64)tcp__sys_listen((u16)arg1);
}
u64 sys_tcp_accept_handler(u64 arg1, u64 arg2, u64 arg3)
{
    u32 *client_ip = (u32 *)arg2;
    u16 *client_port = (u16 *)arg3;
    u32 kip = 0;
    u16 kport = 0;
    i64 res = tcp__sys_accept((i64)arg1, client_ip ? &kip : 0, client_port ? &kport : 0);
    if (res >= 0)
    {
        if (client_ip && uaccess__to_user(client_ip, &kip, sizeof(u32)) != 0)
        {
            tcp__sys_close(res);
            return (u64)-err_fault;
        }
        if (client_port && uaccess__to_user(client_port, &kport, sizeof(u16)) != 0)
        {
            tcp__sys_close(res);
            return (u64)-err_fault;
        }
    }
    return (u64)res;
}
u64 sys_net_poll_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    net__poll();
    return 0;
}
u64 sys_udp_bind_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (arg1 > 0xFFFFULL)
        return (u64)-err_inval;
    return (u64)udp__sys_bind((u16)arg1);
}
u64 sys_udp_close_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    udp__sys_close((i64)arg1);
    return 0;
}
u64 sys_udp_recv_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_udp_recv_args kargs;
    if (!arg1 || uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (!kargs.buf_)
        return (u64)-err_fault;
    if (kargs.max_len_ == 0)
        return (u64)-err_inval;
    u8 kbuf[2048];
    u16 chunk = kargs.max_len_ < sizeof(kbuf) ? kargs.max_len_ : (u16)sizeof(kbuf);
    u32 ksrc_ip = 0;
    u16 ksrc_port = 0;
    i64 got = udp__sys_recv(kargs.sock_idx_, kbuf, chunk, kargs.src_ip_ ? &ksrc_ip : 0, kargs.src_port_ ? &ksrc_port : 0);
    if (got > 0 && uaccess__to_user(kargs.buf_, kbuf, (u64)got) != 0)
        return (u64)-err_fault;
    if (got >= 0)
    {
        if (kargs.src_ip_ &&
            uaccess__to_user(kargs.src_ip_, &ksrc_ip, sizeof(u32)) != 0)
            return (u64)-err_fault;
        if (kargs.src_port_ &&
            uaccess__to_user(kargs.src_port_, &ksrc_port, sizeof(u16)) != 0)
            return (u64)-err_fault;
    }
    return (u64)got;
}
u64 sys_udp_send_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_udp_send_args kargs;
    if (!arg1 || uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (kargs.len_ == 0)
    {
        return (u64)udp__sys_send(kargs.dest_ip_, kargs.dest_port_, kargs.src_port_, 0, 0);
    }
    if (kargs.len_ > 1472U)
        return (u64)-err_msgsize;
    u8 kbuf[1472];
    if (!kargs.buf_ || uaccess__from_user(kbuf, kargs.buf_, kargs.len_) != 0)
        return (u64)-err_fault;
    return (u64)udp__sys_send(kargs.dest_ip_, kargs.dest_port_, kargs.src_port_, kbuf, kargs.len_);
}

// end