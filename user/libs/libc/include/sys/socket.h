// socket.h
// last updated: 27/12/2026
#pragma once
#include <stdint.h>
#include <sys/types.h>
#define TCP_STATE_CLOSED 0
#define TCP_STATE_SYN_SENT 1
#define TCP_STATE_ESTABLISHED 2
#define TCP_STATE_FIN_WAIT_1 3
#define TCP_STATE_FIN_WAIT_2 4
#define TCP_STATE_TIME_WAIT 5
#define TCP_STATE_CLOSE_WAIT 6
#define TCP_STATE_LAST_ACK 7
#define TCP_STATE_LISTEN 8
#define TCP_STATE_SYN_RECEIVED 9
#define AF_UNSPEC 0
#define AF_UNIX 1
#define AF_LOCAL AF_UNIX
#define AF_INET 2
#define AF_INET6 10
#define PF_UNSPEC AF_UNSPEC
#define PF_UNIX AF_UNIX
#define PF_LOCAL AF_UNIX
#define PF_INET AF_INET
#define PF_INET6 AF_INET6
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define SOCK_RDM 4
#define SOCK_SEQPACKET 5
#define SOCK_NONBLOCK 0x800
#define SOCK_CLOEXEC 0x80000
#define MSG_DONTWAIT 0x1
#define MSG_PEEK 0x2
#define MSG_CTRUNC 0x8
#define MSG_TRUNC 0x20
#define MSG_WAITALL 0x100
#define MSG_NOSIGNAL 0x4000
#define MSG_CMSG_CLOEXEC 0x40000000
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define SOMAXCONN 128
#define SOL_SOCKET 1
#define SO_DEBUG 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_DONTROUTE 5
#define SO_BROADCAST 6
#define SO_SNDBUF 7
#define SO_RCVBUF 8
#define SO_KEEPALIVE 9
#define SO_OOBINLINE 10
#define SO_LINGER 13
#define SO_REUSEPORT 15
#define SO_PEERCRED 17
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SO_ACCEPTCONN 30
#ifndef _STRUCT_IOVEC_DEFINED
#define _STRUCT_IOVEC_DEFINED
struct iovec
{
    void *iov_base;
    unsigned long iov_len;
};
#endif
struct linger
{
    int l_onoff;
    int l_linger;
};
struct ucred
{
    pid_t pid;
    uid_t uid;
    gid_t gid;
};
struct msghdr
{
    void *msg_name;
    unsigned int msg_namelen;
    struct iovec *msg_iov;
    unsigned long msg_iovlen;
    void *msg_control;
    unsigned long msg_controllen;
    int msg_flags;
};
struct cmsghdr
{
    unsigned long cmsg_len;
    int cmsg_level;
    int cmsg_type;
};
#define SCM_RIGHTS 1
#define CMSG_ALIGN(len) (((len) + sizeof(unsigned long) - 1) & ~(sizeof(unsigned long) - 1))
#define CMSG_SPACE(len) (CMSG_ALIGN(sizeof(struct cmsghdr)) + CMSG_ALIGN(len))
#define CMSG_LEN(len) (CMSG_ALIGN(sizeof(struct cmsghdr)) + (len))
#define CMSG_DATA(cmsg) ((unsigned char *)(cmsg) + CMSG_ALIGN(sizeof(struct cmsghdr)))
#define CMSG_FIRSTHDR(mhdr) ((mhdr)->msg_controllen >= sizeof(struct cmsghdr) ? (struct cmsghdr *)(mhdr)->msg_control : (struct cmsghdr *)0)
#define CMSG_NXTHDR(mhdr, cmsg) __cmsg_nxthdr((mhdr), (cmsg))
static __inline__ struct cmsghdr *__cmsg_nxthdr(const struct msghdr *mhdr, const struct cmsghdr *cmsg)
{
    if (!cmsg)
        return CMSG_FIRSTHDR(mhdr);
    unsigned long step = CMSG_ALIGN(cmsg->cmsg_len);
    if (step < sizeof(struct cmsghdr))
        return (struct cmsghdr *)0;
    const unsigned char *next = (const unsigned char *)cmsg + step;
    const unsigned char *end = (const unsigned char *)mhdr->msg_control + mhdr->msg_controllen;
    if (next + sizeof(struct cmsghdr) > end)
        return (struct cmsghdr *)0;
    return (struct cmsghdr *)next;
}
typedef uint16_t sa_family_t;
typedef uint16_t in_port_t;
typedef uint32_t in_addr_t;
struct in_addr
{
    in_addr_t s_addr;
};
struct sockaddr
{
    sa_family_t sa_family;
    char sa_data[14];
};
struct sockaddr_storage
{
    sa_family_t ss_family;
    char __ss_padding[126];
};
struct sockaddr_in
{
    sa_family_t sin_family;
    in_port_t sin_port;
    struct in_addr sin_addr;
    char sin_zero[8];
};
typedef uint32_t socklen_t;
#ifdef __cplusplus
extern "C"
{
#endif
    int socket(int domain, int type, int protocol);
    int socketpair(int domain, int type, int protocol, int sv[2]);
    int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
    int listen(int sockfd, int backlog);
    int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
    int accept4(int sockfd, struct sockaddr *addr, socklen_t *addrlen, int flags);
    int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
    long long send(int sockfd, const void *buf, unsigned long len, int flags);
    long long recv(int sockfd, void *buf, unsigned long len, int flags);
    long long sendto(int sockfd, const void *buf, unsigned long len, int flags, const struct sockaddr *dest_addr, socklen_t addrlen);
    long long recvfrom(int sockfd, void *buf, unsigned long len, int flags, struct sockaddr *src_addr, socklen_t *addrlen);
    long long sendmsg(int sockfd, const struct msghdr *msg, int flags);
    long long recvmsg(int sockfd, struct msghdr *msg, int flags);
    int shutdown(int sockfd, int how);
    int setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen);
    int getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen);
    int getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
    int getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
    int close(int sockfd);
    uint32_t htonl(uint32_t hostlong);
    uint16_t htons(uint16_t hostshort);
    uint32_t ntohl(uint32_t netlong);
    uint16_t ntohs(uint16_t netshort);
    in_addr_t inet_addr(const char *cp);
    struct sys_udp_recv_args
    {
        long long sock_idx;
        void *buf;
        unsigned short max_len;
        unsigned int *src_ip;
        unsigned short *src_port;
    };
    struct sys_udp_send_args
    {
        unsigned int dest_ip;
        unsigned short dest_port;
        unsigned short src_port;
        const void *buf;
        unsigned short len;
    };
    long long tcp_connect(unsigned int dest_ip, unsigned short dest_port);
    long long tcp_listen(unsigned short port);
    long long tcp_accept(long long sock, unsigned int *client_ip, unsigned short *client_port);
    long long tcp_send(long long sock, const void *data, unsigned short len);
    long long tcp_recv(long long sock, void *buf, unsigned short max_len);
    long long tcp_close(long long sock);
    long long tcp_status(long long sock);
    long long tcp_data_available(long long sock);
    long long udp_bind(unsigned short port);
    long long udp_recv(long long sock_idx, void *buf, unsigned short max_len, unsigned int *src_ip, unsigned short *src_port);
    void udp_close(long long sock_idx);
    long long udp_send(unsigned int dest_ip, unsigned short dest_port, unsigned short src_port, const void *buf, unsigned short len);
    void net_poll(void);
#ifdef __cplusplus
}
#endif

// end