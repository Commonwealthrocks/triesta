// sys_net.c
// last updated: 21/12/2026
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
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_tcp_send_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_tcp_recv_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_tcp_close_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_tcp_status_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_tcp_data_available_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_tcp_listen_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_tcp_accept_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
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
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_udp_close_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_udp_recv_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}
u64 sys_udp_send_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return (u64)-err_nosys;
}

// end