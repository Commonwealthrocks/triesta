// in.h
// last updated: 27/12/2026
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
#define IP_TOS 1
#define IP_TTL 2
#define IP_OPTIONS 4
#define IP_MULTICAST_IF 32
#define IP_MULTICAST_TTL 33
#define IP_MULTICAST_LOOP 34
#define IP_ADD_MEMBERSHIP 35
#define IP_DROP_MEMBERSHIP 36
#define IP_ADD_SOURCE_MEMBERSHIP 39
#define IP_DROP_SOURCE_MEMBERSHIP 40
#define MCAST_JOIN_SOURCE_GROUP 46
#define MCAST_LEAVE_SOURCE_GROUP 47
#define IPV6_UNICAST_HOPS 16
#define IPV6_MULTICAST_IF 17
#define IPV6_MULTICAST_HOPS 18
#define IPV6_MULTICAST_LOOP 19
#define IPV6_ADD_MEMBERSHIP 20
#define IPV6_DROP_MEMBERSHIP 21
#define IPV6_V6ONLY 26
struct in6_addr
{
    uint8_t s6_addr[16];
};
extern const struct in6_addr in6addr_any;
extern const struct in6_addr in6addr_loopback;
struct sockaddr_in6
{
    sa_family_t sin6_family;
    in_port_t sin6_port;
    uint32_t sin6_flowinfo;
    struct in6_addr sin6_addr;
    uint32_t sin6_scope_id;
};
struct ip_mreq
{
    struct in_addr imr_multiaddr;
    struct in_addr imr_interface;
};
struct ip_mreq_source
{
    struct in_addr imr_multiaddr;
    struct in_addr imr_interface;
    struct in_addr imr_sourceaddr;
};
struct ipv6_mreq
{
    struct in6_addr ipv6mr_multiaddr;
    unsigned int ipv6mr_interface;
};
struct group_source_req
{
    uint32_t gsr_interface;
    struct sockaddr_storage gsr_group;
    struct sockaddr_storage gsr_source;
};
#define IN6ADDR_ANY_INIT \
    {                    \
        {0}}
#define IN6ADDR_LOOPBACK_INIT \
    {                         \
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}}
#define IN6_IS_ADDR_UNSPECIFIED(a) \
    (((const uint8_t *)(a))[0] == 0 && ((const uint8_t *)(a))[1] == 0 && ((const uint8_t *)(a))[2] == 0 && ((const uint8_t *)(a))[3] == 0 && \
     ((const uint8_t *)(a))[4] == 0 && ((const uint8_t *)(a))[5] == 0 && ((const uint8_t *)(a))[6] == 0 && ((const uint8_t *)(a))[7] == 0 && \
     ((const uint8_t *)(a))[8] == 0 && ((const uint8_t *)(a))[9] == 0 && ((const uint8_t *)(a))[10] == 0 && ((const uint8_t *)(a))[11] == 0 && \
     ((const uint8_t *)(a))[12] == 0 && ((const uint8_t *)(a))[13] == 0 && ((const uint8_t *)(a))[14] == 0 && ((const uint8_t *)(a))[15] == 0)
#define IN6_IS_ADDR_LOOPBACK(a) \
    (((const uint8_t *)(a))[0] == 0 && ((const uint8_t *)(a))[1] == 0 && ((const uint8_t *)(a))[2] == 0 && ((const uint8_t *)(a))[3] == 0 && \
     ((const uint8_t *)(a))[4] == 0 && ((const uint8_t *)(a))[5] == 0 && ((const uint8_t *)(a))[6] == 0 && ((const uint8_t *)(a))[7] == 0 && \
     ((const uint8_t *)(a))[8] == 0 && ((const uint8_t *)(a))[9] == 0 && ((const uint8_t *)(a))[10] == 0 && ((const uint8_t *)(a))[11] == 0 && \
     ((const uint8_t *)(a))[12] == 0 && ((const uint8_t *)(a))[13] == 0 && ((const uint8_t *)(a))[14] == 0 && ((const uint8_t *)(a))[15] == 1)
#define IN6_IS_ADDR_MULTICAST(a) (((const uint8_t *)(a))[0] == 0xFF)
#define IN6_IS_ADDR_LINKLOCAL(a) \
    (((const uint8_t *)(a))[0] == 0xFE && (((const uint8_t *)(a))[1] & 0xC0) == 0x80)
#define IN6_IS_ADDR_SITELOCAL(a) \
    (((const uint8_t *)(a))[0] == 0xFE && (((const uint8_t *)(a))[1] & 0xC0) == 0xC0)
#define IN6_IS_ADDR_V4MAPPED(a) \
    (((const uint8_t *)(a))[0] == 0 && ((const uint8_t *)(a))[1] == 0 && ((const uint8_t *)(a))[2] == 0 && ((const uint8_t *)(a))[3] == 0 && \
     ((const uint8_t *)(a))[4] == 0 && ((const uint8_t *)(a))[5] == 0 && ((const uint8_t *)(a))[6] == 0 && ((const uint8_t *)(a))[7] == 0 && \
     ((const uint8_t *)(a))[8] == 0 && ((const uint8_t *)(a))[9] == 0 && ((const uint8_t *)(a))[10] == 0xFF && ((const uint8_t *)(a))[11] == 0xFF)
#define IN6_IS_ADDR_V4COMPAT(a) \
    (((const uint8_t *)(a))[0] == 0 && ((const uint8_t *)(a))[1] == 0 && ((const uint8_t *)(a))[2] == 0 && ((const uint8_t *)(a))[3] == 0 && \
     ((const uint8_t *)(a))[4] == 0 && ((const uint8_t *)(a))[5] == 0 && ((const uint8_t *)(a))[6] == 0 && ((const uint8_t *)(a))[7] == 0 && \
     ((const uint8_t *)(a))[8] == 0 && ((const uint8_t *)(a))[9] == 0 && ((const uint8_t *)(a))[10] == 0 && ((const uint8_t *)(a))[11] == 0 && \
     !(((const uint8_t *)(a))[12] == 0 && ((const uint8_t *)(a))[13] == 0 && ((const uint8_t *)(a))[14] == 0 && ((const uint8_t *)(a))[15] <= 1))

// end