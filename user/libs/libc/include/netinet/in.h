// in.h
// last updated: 17/11/2026
#pragma once
#include <sys/socket.h>
#define IPPROTO_IP 0
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_IPV6 41
#define INADDR_ANY ((in_addr_t)0x00000000U)
#define INADDR_BROADCAST ((in_addr_t)0xFFFFFFFFU)
#define INADDR_NONE ((in_addr_t)0xFFFFFFFFU)
#define INADDR_LOOPBACK ((in_addr_t)0x7F000001U)
#define IN_LOOPBACKNET 127
#define IPPORT_RESERVED 1024
#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46
struct in6_addr
{
    uint8_t s6_addr[16];
};
struct sockaddr_in6
{
    sa_family_t sin6_family;
    in_port_t sin6_port;
    uint32_t sin6_flowinfo;
    struct in6_addr sin6_addr;
    uint32_t sin6_scope_id;
};
#define IN6ADDR_ANY_INIT \
    {                    \
        {{0}}            \
    }
#define IN6ADDR_LOOPBACK_INIT               \
    {                                       \
        {{0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1}} \
    }

// end