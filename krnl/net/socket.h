// socket.h
// last updated: 27/12/2026
#pragma once
#include "types.h"
#include "fs/vfs.h"
#define KRNL_AF_UNSPEC 0
#define KRNL_AF_UNIX 1
#define KRNL_AF_INET 2
#define KRNL_SOCK_STREAM 1
#define KRNL_SOCK_DGRAM 2
#define KRNL_SOCK_NONBLOCK 0x800
#define KRNL_SOCK_CLOEXEC 0x80000
#define KRNL_MSG_DONTWAIT 0x1
#define KRNL_MSG_PEEK 0x2
#define KRNL_MSG_CTRUNC 0x8
#define KRNL_MSG_WAITALL 0x100
#define KRNL_MSG_NOSIGNAL 0x4000
#define KRNL_MSG_CMSG_CLOEXEC 0x40000000
#define KRNL_SHUT_RD 0
#define KRNL_SHUT_WR 1
#define KRNL_SHUT_RDWR 2
#define KRNL_SOL_SOCKET 1
#define KRNL_SO_REUSEADDR 2
#define KRNL_SO_TYPE 3
#define KRNL_SO_ERROR 4
#define KRNL_SO_BROADCAST 6
#define KRNL_SO_SNDBUF 7
#define KRNL_SO_RCVBUF 8
#define KRNL_SO_KEEPALIVE 9
#define KRNL_SO_REUSEPORT 15
#define KRNL_SO_PEERCRED 17
#define KRNL_SO_RCVTIMEO 20
#define KRNL_SO_SNDTIMEO 21
#define KRNL_SO_ACCEPTCONN 30
#define KRNL_IPPROTO_IP 0
#define KRNL_IP_TOS 1
#define KRNL_IP_OPTIONS 4
#define KRNL_IPPROTO_TCP 6
#define KRNL_TCP_NODELAY 1
#define KRNL_TCP_MAXSEG 2
struct krnl_ucred
{
    i32 pid_;
    u32 uid_;
    u32 gid_;
};
struct krnl_sockaddr
{
    u16 sa_family_;
    char sa_data_[14];
} __attribute__((packed));
struct krnl_sockaddr_in
{
    u16 sin_family_;
    u16 sin_port_;
    u32 sin_addr_;
    u8 sin_zero_[8];
} __attribute__((packed));
struct krnl_sockaddr_un
{
    u16 sun_family_;
    char sun_path_[108];
} __attribute__((packed));
int sock__poll_events(struct vfs_node *node, i16 requested_events);
u64 sys_socket_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_socketpair_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_bind_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_listen_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_accept_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_accept4_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_connect_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_sendto_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_recvfrom_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_sendmsg_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_recvmsg_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_shutdown_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_setsockopt_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_getsockopt_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_getsockname_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_getpeername_handler(u64 arg1, u64 arg2, u64 arg3);

// end