// socket.c
// last updated: 27/12/2026
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <triesta_types.h>
#include <unistd.h>
#include "tcb.h"
extern i64 __syscall_ret(i64 ret);
i64 tcp_connect(u32 dest_ip, u16 dest_port)
{
    return syscall2(SYS_TCP_CONNECT, dest_ip, dest_port);
}
i64 tcp_listen(u16 port)
{
    return syscall1(SYS_TCP_LISTEN, port);
}
i64 tcp_accept(i64 sock, u32 *client_ip, u16 *client_port)
{
    return syscall3(SYS_TCP_ACCEPT, sock, (i64)client_ip, (i64)client_port);
}
i64 tcp_send(i64 sock, const void *data, u16 len)
{
    return syscall3(SYS_TCP_SEND, sock, (i64)data, len);
}
i64 tcp_recv(i64 sock, void *buf, u16 max_len)
{
    return syscall3(SYS_TCP_RECV, sock, (i64)buf, max_len);
}
i64 tcp_close(i64 sock)
{
    return syscall1(SYS_TCP_CLOSE, sock);
}
i64 tcp_status(i64 sock)
{
    return syscall1(SYS_TCP_STATUS, sock);
}
i64 tcp_data_available(i64 sock)
{
    return syscall1(SYS_TCP_DATA_AVAILABLE, sock);
}
void net_poll(void)
{
    syscall0(SYS_NET_POLL);
}
i64 udp_bind(u16 port)
{
    return syscall1(SYS_UDP_BIND, port);
}
i64 udp_recv(i64 sock_idx, void *buf, u16 max_len, u32 *out_src_ip, u16 *out_src_port)
{
    struct sys_udp_recv_args args = {sock_idx, buf, max_len, out_src_ip, out_src_port};
    return syscall1(SYS_UDP_RECV, (i64)&args);
}
void udp_close(i64 sock_idx)
{
    syscall1(SYS_UDP_CLOSE, sock_idx);
}
i64 udp_send(u32 dest_ip, u16 dest_port, u16 src_port, const void *buf, u16 len)
{
    struct sys_udp_send_args args = {dest_ip, dest_port, src_port, buf, len};
    return syscall1(SYS_UDP_SEND, (i64)&args);
}
u32 htonl(u32 hostlong)
{
    return ((hostlong & 0xFF) << 24) | ((hostlong & 0xFF00) << 8) | ((hostlong & 0xFF0000) >> 8) | ((hostlong & 0xFF000000) >> 24);
}
u16 htons(u16 hostshort)
{
    return ((hostshort & 0xFF) << 8) | ((hostshort & 0xFF00) >> 8);
}
u32 ntohl(u32 netlong)
{
    return htonl(netlong);
}
u16 ntohs(u16 netshort)
{
    return htons(netshort);
}
in_addr_t inet_addr(const char *cp)
{
    if (!cp || !cp[0])
        return 0xFFFFFFFF;
    u32 parts[4] = {0, 0, 0, 0};
    int count = 0;
    bool has_digit = false;
    for (const char *p = cp; *p; p++)
    {
        if (*p >= '0' && *p <= '9')
        {
            parts[count] = parts[count] * 10U + (u32)(*p - '0');
            if (parts[count] > 255U)
                return 0xFFFFFFFF;
            has_digit = true;
        }
        else if (*p == '.')
        {
            if (!has_digit || count >= 3)
                return 0xFFFFFFFF;
            count++;
            has_digit = false;
        }
        else
            return 0xFFFFFFFF;
    }
    if (count != 3 || !has_digit)
        return 0xFFFFFFFF;
    return htonl((parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3]);
}
int socket(int domain, int type, int protocol)
{
    return (int)__syscall_ret(syscall3(SYS_SOCKET, (i64)domain, (i64)type, (i64)protocol));
}
int socketpair(int domain, int type, int protocol, int sv[2])
{
    struct sys_socketpair_args args;
    args.domain = domain;
    args.type = type;
    args.protocol = protocol;
    args.sv = sv;
    return (int)__syscall_ret(syscall1(SYS_SOCKETPAIR, (i64)&args));
}
int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen)
{
    return (int)__syscall_ret(syscall3(SYS_BIND, (i64)sockfd, (i64)addr, (i64)addrlen));
}
int listen(int sockfd, int backlog)
{
    return (int)__syscall_ret(syscall2(SYS_LISTEN, (i64)sockfd, (i64)backlog));
}
int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return (int)__syscall_ret(syscall3(SYS_ACCEPT, (i64)sockfd, (i64)addr, (i64)addrlen));
}
int accept4(int sockfd, struct sockaddr *addr, socklen_t *addrlen, int flags)
{
    struct sys_accept4_args args;
    args.fd = sockfd;
    args.flags = flags;
    args.addr = addr;
    args.addrlen = addrlen;
    return (int)__syscall_ret(syscall1(SYS_ACCEPT4, (i64)&args));
}
int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen)
{
    return (int)__syscall_ret(syscall3(SYS_CONNECT, (i64)sockfd, (i64)addr, (i64)addrlen));
}
i64 sendto(int sockfd, const void *buf, unsigned long len, int flags, const struct sockaddr *dest_addr, socklen_t addrlen)
{
    struct sys_sendto_args args;
    args.fd = sockfd;
    args.flags = flags;
    args.buf = buf;
    args.len = (u64)len;
    args.dest_addr = dest_addr;
    args.addrlen = addrlen;
    return __syscall_ret(syscall1(SYS_SENDTO, (i64)&args));
}
i64 recvfrom(int sockfd, void *buf, unsigned long len, int flags, struct sockaddr *src_addr, socklen_t *addrlen)
{
    struct sys_recvfrom_args args;
    args.fd = sockfd;
    args.flags = flags;
    args.buf = buf;
    args.len = (u64)len;
    args.src_addr = src_addr;
    args.addrlen = addrlen;
    return __syscall_ret(syscall1(SYS_RECVFROM, (i64)&args));
}
i64 send(int sockfd, const void *buf, unsigned long len, int flags)
{
    return sendto(sockfd, buf, len, flags, NULL, 0);
}
i64 recv(int sockfd, void *buf, unsigned long len, int flags)
{
    return recvfrom(sockfd, buf, len, flags, NULL, NULL);
}
i64 sendmsg(int sockfd, const struct msghdr *msg, int flags)
{
    if (!msg)
    {
        errno = EINVAL;
        return -1;
    }
    int pass_fds[32];
    int num_fds = 0;
    if (msg->msg_controllen > 0)
    {
        if (!msg->msg_control)
        {
            errno = EFAULT;
            return -1;
        }
        for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(msg); cmsg != NULL; cmsg = CMSG_NXTHDR((struct msghdr *)msg, cmsg))
        {
            if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_RIGHTS)
            {
                if (cmsg->cmsg_len < CMSG_LEN(0))
                {
                    errno = EINVAL;
                    return -1;
                }
                usize data_bytes = (usize)(cmsg->cmsg_len - CMSG_LEN(0));
                int n = (int)(data_bytes / sizeof(int));
                if (num_fds + n > 32)
                {
                    errno = EINVAL;
                    return -1;
                }
                const int *fds_in = (const int *)CMSG_DATA(cmsg);
                for (int i = 0; i < n; i++)
                    pass_fds[num_fds++] = fds_in[i];
            }
            else
            {
                errno = EOPNOTSUPP;
                return -1;
            }
        }
    }
    if (num_fds == 0)
    {
        if (msg->msg_iovlen == 0)
            return sendto(sockfd, NULL, 0, flags, (const struct sockaddr *)msg->msg_name, (socklen_t)msg->msg_namelen);
        if (!msg->msg_iov)
        {
            errno = EFAULT;
            return -1;
        }
        if (msg->msg_iovlen == 1)
            return sendto(sockfd, msg->msg_iov[0].iov_base, (unsigned long)msg->msg_iov[0].iov_len, flags, (const struct sockaddr *)msg->msg_name, (socklen_t)msg->msg_namelen);
    }
    if (msg->msg_iovlen > 0 && !msg->msg_iov)
    {
        errno = EFAULT;
        return -1;
    }
    usize total = 0;
    for (unsigned long i = 0; i < msg->msg_iovlen; i++)
    {
        usize part = (usize)msg->msg_iov[i].iov_len;
        if (total > ((usize)-1) - part)
        {
            errno = EINVAL;
            return -1;
        }
        total += part;
    }
    const void *payload = NULL;
    char *tmp = NULL;
    if (msg->msg_iovlen == 1)
        payload = msg->msg_iov[0].iov_base;
    else if (total > 0)
    {
        tmp = malloc(total);
        if (!tmp)
        {
            errno = ENOMEM;
            return -1;
        }
        usize off = 0;
        for (unsigned long i = 0; i < msg->msg_iovlen; i++)
        {
            usize part = (usize)msg->msg_iov[i].iov_len;
            if (part > 0)
            {
                memcpy(tmp + off, msg->msg_iov[i].iov_base, part);
                off += part;
            }
        }
        payload = tmp;
    }
    i64 ret;
    if (num_fds > 0)
    {
        struct sys_sendmsg_args sargs;
        sargs.fd = sockfd;
        sargs.flags = flags;
        sargs.buf = payload;
        sargs.len = (u64)total;
        sargs.pass_fds = pass_fds;
        sargs.num_fds = num_fds;
        ret = __syscall_ret(syscall1(SYS_SENDMSG, (i64)&sargs));
    }
    else
        ret = sendto(sockfd, payload, (unsigned long)total, flags, (const struct sockaddr *)msg->msg_name, (socklen_t)msg->msg_namelen);
    free(tmp);
    return ret;
}
i64 recvmsg(int sockfd, struct msghdr *msg, int flags)
{
    if (!msg)
    {
        errno = EINVAL;
        return -1;
    }
    unsigned long orig_ctrllen = msg->msg_controllen;
    msg->msg_flags = 0;
    msg->msg_controllen = 0;
    socklen_t namelen = (socklen_t)msg->msg_namelen;
    socklen_t *namelen_p = msg->msg_name ? &namelen : NULL;
    int max_fds = 0;
    if (msg->msg_control && orig_ctrllen >= CMSG_SPACE(sizeof(int)))
    {
        usize hdr_space = CMSG_ALIGN(sizeof(struct cmsghdr));
        if (orig_ctrllen > hdr_space)
        {
            max_fds = (int)((orig_ctrllen - hdr_space) / sizeof(int));
            if (max_fds > 16)
                max_fds = 32;
        }
    }
    if (max_fds == 0 && msg->msg_name)
    {
        if (msg->msg_iovlen == 0)
        {
            i64 ret = recvfrom(sockfd, NULL, 0, flags, (struct sockaddr *)msg->msg_name, namelen_p);
            if (ret >= 0 && namelen_p)
                msg->msg_namelen = namelen;
            return ret;
        }
        if (!msg->msg_iov)
        {
            errno = EFAULT;
            return -1;
        }
        if (msg->msg_iovlen == 1)
        {
            i64 ret = recvfrom(sockfd, msg->msg_iov[0].iov_base, (unsigned long)msg->msg_iov[0].iov_len, flags, (struct sockaddr *)msg->msg_name, namelen_p);
            if (ret >= 0 && namelen_p)
                msg->msg_namelen = namelen;
            return ret;
        }
    }
    if (msg->msg_iovlen > 0 && !msg->msg_iov)
    {
        errno = EFAULT;
        return -1;
    }
    usize total = 0;
    for (unsigned long i = 0; i < msg->msg_iovlen; i++)
    {
        usize part = (usize)msg->msg_iov[i].iov_len;
        if (total > ((usize)-1) - part)
        {
            errno = EINVAL;
            return -1;
        }
        total += part;
    }
    char *tmp = NULL;
    void *rx_buf = NULL;
    if (msg->msg_iovlen == 1)
        rx_buf = msg->msg_iov[0].iov_base;
    else if (total > 0)
    {
        tmp = malloc(total);
        if (!tmp)
        {
            errno = ENOMEM;
            return -1;
        }
        rx_buf = tmp;
    }
    i64 ret;
    if (max_fds > 0 || !msg->msg_name)
    {
        int recv_fds[32];
        int num_fds_out = 0;
        int msg_flags_out = 0;
        struct sys_recvmsg_args rargs;
        rargs.fd = sockfd;
        rargs.flags = flags;
        rargs.buf = rx_buf;
        rargs.len = (u64)total;
        rargs.recv_fds = max_fds > 0 ? recv_fds : NULL;
        rargs.max_fds = max_fds;
        rargs.num_fds_out = max_fds > 0 ? &num_fds_out : NULL;
        rargs.msg_flags_out = &msg_flags_out;
        ret = __syscall_ret(syscall1(SYS_RECVMSG, (i64)&rargs));
        if (ret >= 0)
        {
            msg->msg_flags |= msg_flags_out;
            if (num_fds_out > 0)
            {
                if (num_fds_out > max_fds)
                    num_fds_out = max_fds;
                msg->msg_controllen = orig_ctrllen;
                struct cmsghdr *cmsg = CMSG_FIRSTHDR(msg);
                if (cmsg)
                {
                    usize payload_sz = (usize)num_fds_out * sizeof(int);
                    cmsg->cmsg_level = SOL_SOCKET;
                    cmsg->cmsg_type = SCM_RIGHTS;
                    cmsg->cmsg_len = CMSG_LEN(payload_sz);
                    memcpy(CMSG_DATA(cmsg), recv_fds, payload_sz);
                    msg->msg_controllen = CMSG_SPACE(payload_sz);
                }
            }
        }
    }
    else
        ret = recvfrom(sockfd, rx_buf, (unsigned long)total, flags, (struct sockaddr *)msg->msg_name, namelen_p);
    if (ret > 0 && tmp)
    {
        usize rem = (usize)ret;
        usize off = 0;
        for (unsigned long i = 0; i < msg->msg_iovlen && rem > 0; i++)
        {
            usize part = (usize)msg->msg_iov[i].iov_len;
            if (part > rem)
                part = rem;
            if (part > 0)
            {
                memcpy(msg->msg_iov[i].iov_base, tmp + off, part);
                off += part;
                rem -= part;
            }
        }
    }
    if (ret >= 0 && namelen_p)
        msg->msg_namelen = namelen;
    free(tmp);
    return ret;
}
int shutdown(int sockfd, int how)
{
    return (int)__syscall_ret(syscall2(SYS_SHUTDOWN, (i64)sockfd, (i64)how));
}
int setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen)
{
    struct sys_sockopt_args args;
    args.fd = sockfd;
    args.level = level;
    args.optname = optname;
    args.optval = (void *)optval;
    args.optlen = optlen;
    args.optlen_ptr = NULL;
    return (int)__syscall_ret(syscall1(SYS_SETSOCKOPT, (i64)&args));
}
int getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen)
{
    struct sys_sockopt_args args;
    args.fd = sockfd;
    args.level = level;
    args.optname = optname;
    args.optval = optval;
    args.optlen = 0;
    args.optlen_ptr = optlen;
    return (int)__syscall_ret(syscall1(SYS_GETSOCKOPT, (i64)&args));
}
int getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return (int)__syscall_ret(syscall3(SYS_GETSOCKNAME, (i64)sockfd, (i64)addr, (i64)addrlen));
}
int getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return (int)__syscall_ret(syscall3(SYS_GETPEERNAME, (i64)sockfd, (i64)addr, (i64)addrlen));
}
int _socket_close(int sockfd)
{
    return close(sockfd);
}
int getnameinfo(const struct sockaddr *addr, socklen_t addrlen, char *host, socklen_t hostlen, char *serv, socklen_t servlen, int flags)
{
    (void)flags;
    if (!addr || addrlen < (socklen_t)sizeof(struct sockaddr_in) || addr->sa_family != AF_INET)
        return EAI_FAMILY;
    const struct sockaddr_in *sin = (const struct sockaddr_in *)addr;
    if (host && hostlen > 0)
    {
        u32 ip = sin->sin_addr.s_addr;
        int n = snprintf(host, hostlen, "%u.%u.%u.%u", (u32)(ip & 0xFFU), (u32)((ip >> 8) & 0xFFU), (u32)((ip >> 16) & 0xFFU), (u32)((ip >> 24) & 0xFFU));
        if (n < 0 || (socklen_t)n >= hostlen)
            return EAI_OVERFLOW;
    }
    if (serv && servlen > 0)
    {
        u16 port = ntohs(sin->sin_port);
        int n = snprintf(serv, servlen, "%u", (u32)port);
        if (n < 0 || (socklen_t)n >= servlen)
            return EAI_OVERFLOW;
    }
    return 0;
}
char *inet_ntoa(struct in_addr in)
{
    static char fallback__[16];
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    char *buf = tcb ? tcb->inet_ntoa_buf_ : fallback__;
    u32 ip = ntohl(in.s_addr);
    snprintf(buf, 16, "%u.%u.%u.%u", (ip >> 24) & 0xFF, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF);
    return buf;
}
int inet_aton(const char *cp, struct in_addr *inp)
{
    if (!cp || !cp[0])
        return 0;
    u32 parts[4];
    int count = 0;
    const char *p = cp;
    while (count < 4)
    {
        if (*p < '0' || *p > '9')
            return 0;
        char *end = NULL;
        unsigned long val = strtoul(p, &end, 0);
        if (!end || end == p || val > 0xFFFFFFFFUL)
            return 0;
        parts[count++] = (u32)val;
        if (*end == '\0')
            break;
        if (*end != '.' || count == 4)
            return 0;
        p = end + 1;
    }
    u32 res = 0;
    if (count == 1)
    {
        res = parts[0];
    }
    else if (count == 2)
    {
        if (parts[0] > 0xFFU || parts[1] > 0xFFFFFFU)
            return 0;
        res = (parts[0] << 24) | parts[1];
    }
    else if (count == 3)
    {
        if (parts[0] > 0xFFU || parts[1] > 0xFFU || parts[2] > 0xFFFFU)
            return 0;
        res = (parts[0] << 24) | (parts[1] << 16) | parts[2];
    }
    else
    {
        if (parts[0] > 0xFFU || parts[1] > 0xFFU || parts[2] > 0xFFU || parts[3] > 0xFFU)
            return 0;
        res = (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
    }
    if (inp)
        inp->s_addr = htonl(res);
    return 1;
}
int inet_pton(int af, const char *src, void *dst)
{
    if (!src || !dst)
        return 0;
    if (af != AF_INET)
    {
        errno = EAFNOSUPPORT;
        return -1;
    }
    in_addr_t addr = inet_addr(src);
    if (addr == INADDR_NONE && strcmp(src, "255.255.255.255") != 0)
        return 0;
    *(in_addr_t *)dst = addr;
    return 1;
}
const char *inet_ntop(int af, const void *src, char *dst, socklen_t size)
{
    if (!src || !dst)
    {
        errno = EINVAL;
        return NULL;
    }
    if (af != AF_INET)
    {
        errno = EAFNOSUPPORT;
        return NULL;
    }
    const struct in_addr *in = (const struct in_addr *)src;
    u32 ip = ntohl(in->s_addr);
    int n = snprintf(dst, size, "%u.%u.%u.%u", (ip >> 24) & 0xFF, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF);
    if (n < 0 || (socklen_t)n >= size)
    {
        errno = ENOSPC;
        return NULL;
    }
    return dst;
}
const char *gai_strerror(int errcode)
{
    switch (errcode)
    {
    case 0:
        return "Success";
    case EAI_BADFLAGS:
        return "Bad value for ai_flags";
    case EAI_NONAME:
        return "Name or service not known";
    case EAI_AGAIN:
        return "Temporary failure in name resolution";
    case EAI_FAIL:
        return "Non-recoverable failure in name resolution";
    case EAI_FAMILY:
        return "ai_family not supported";
    case EAI_SOCKTYPE:
        return "ai_socktype not supported";
    case EAI_SERVICE:
        return "Servname not supported";
    case EAI_MEMORY:
        return "Memory allocation failure";
    case EAI_SYSTEM:
        return "System error";
    default:
        return "Unknown error";
    }
}
void freeaddrinfo(struct addrinfo *res)
{
    while (res)
    {
        struct addrinfo *next = res->ai_next;
        free(res->ai_addr);
        free(res->ai_canonname);
        free(res);
        res = next;
    }
}
static u16 resolve_service_port(const char *service, bool *ok)
{
    *ok = false;
    if (!service || !service[0])
    {
        *ok = true;
        return 0;
    }
    char *end = NULL;
    long p = strtol(service, &end, 10);
    if (end && *end == '\0' && p >= 0 && p <= 65535)
    {
        *ok = true;
        return (u16)p;
    }
    struct servent *se = getservbyname(service, NULL);
    if (se)
    {
        *ok = true;
        return (u16)ntohs((u16)se->s_port);
    }
    static const struct
    {
        const char *name;
        u16 port;
    } known[] = {
        {"http", 80}, {"https", 443}, {"ssh", 22}, {"telnet", 23}, {"domain", 53}, {"ftp", 21}, {"smtp", 25}, {"ntp", 123}};
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
    {
        if (strcmp(service, known[i].name) == 0)
        {
            *ok = true;
            return known[i].port;
        }
    }
    return 0;
}
int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
    if (!res)
        return EAI_NONAME;
    *res = NULL;
    int family = hints ? hints->ai_family : AF_UNSPEC;
    int socktype = hints ? hints->ai_socktype : SOCK_STREAM;
    int protocol = hints ? hints->ai_protocol : 0;
    int flags = hints ? hints->ai_flags : 0;
    if (family != AF_UNSPEC && family != AF_INET)
        return EAI_FAMILY;
    bool port_ok = false;
    u16 port = resolve_service_port(service, &port_ok);
    if (!port_ok)
        return EAI_SERVICE;
    in_addr_t ip = INADDR_LOOPBACK;
    const char *canon = NULL;
    if (!node || !node[0])
    {
        ip = htonl((flags & AI_PASSIVE) ? INADDR_ANY : INADDR_LOOPBACK);
        canon = (flags & AI_PASSIVE) ? "0.0.0.0" : "localhost";
    }
    else if (strcmp(node, "localhost") == 0 || strcmp(node, "triesta") == 0)
    {
        ip = htonl(INADDR_LOOPBACK);
        canon = node;
    }
    else
    {
        ip = inet_addr(node);
        if (ip == INADDR_NONE && strcmp(node, "255.255.255.255") != 0)
        {
            if (flags & AI_NUMERICHOST)
                return EAI_NONAME;
            struct hostent *he = gethostbyname(node);
            if (!he || !he->h_addr_list || !he->h_addr_list[0])
                return EAI_NONAME;
            memcpy(&ip, he->h_addr_list[0], sizeof(in_addr_t));
            canon = (he->h_name && he->h_name[0]) ? he->h_name : node;
        }
        else
        {
            canon = node;
        }
    }
    struct addrinfo *ai = calloc(1, sizeof(struct addrinfo));
    struct sockaddr_in *sin = calloc(1, sizeof(struct sockaddr_in));
    if (!ai || !sin)
    {
        free(ai);
        free(sin);
        return EAI_MEMORY;
    }
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    sin->sin_addr.s_addr = ip;
    ai->ai_family = AF_INET;
    ai->ai_socktype = socktype ? socktype : SOCK_STREAM;
    ai->ai_protocol = protocol;
    ai->ai_addrlen = sizeof(struct sockaddr_in);
    ai->ai_addr = (struct sockaddr *)sin;
    if ((flags & AI_CANONNAME) && canon)
        ai->ai_canonname = strdup(canon);
    *res = ai;
    return 0;
}
const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;
struct triesta_ifaddr_node
{
    struct ifaddrs ifa_;
    char name_[8];
    struct sockaddr_in addr_;
    struct sockaddr_in netmask_;
    struct sockaddr_in broadaddr_;
};
static struct triesta_ifaddr_node *alloc_ifaddr_v4(const char *name, u32 flags, u32 ip_be, u32 mask_be, u32 bcast_be)
{
    struct triesta_ifaddr_node *n = calloc(1, sizeof(struct triesta_ifaddr_node));
    if (!n)
        return NULL;
    strncpy(n->name_, name, sizeof(n->name_) - 1);
    n->ifa_.ifa_name = n->name_;
    n->ifa_.ifa_flags = flags;
    n->addr_.sin_family = AF_INET;
    n->addr_.sin_addr.s_addr = ip_be;
    n->ifa_.ifa_addr = (struct sockaddr *)&n->addr_;
    n->netmask_.sin_family = AF_INET;
    n->netmask_.sin_addr.s_addr = mask_be;
    n->ifa_.ifa_netmask = (struct sockaddr *)&n->netmask_;
    if (bcast_be != 0)
    {
        n->broadaddr_.sin_family = AF_INET;
        n->broadaddr_.sin_addr.s_addr = bcast_be;
        n->ifa_.ifa_broadaddr = (struct sockaddr *)&n->broadaddr_;
    }
    return n;
}
int getifaddrs(struct ifaddrs **ifap)
{
    if (!ifap)
    {
        errno = EINVAL;
        return -1;
    }
    *ifap = NULL;
    struct triesta_ifaddr_node *lo = alloc_ifaddr_v4("lo", 0x49U, htonl(0x7F000001U), htonl(0xFF000000U), 0);
    if (!lo)
    {
        errno = ENOMEM;
        return -1;
    }
    u8 mac[6];
    if (syscall1(SYS_NETINFO, (i64)mac) == 0)
    {
        struct triesta_ifaddr_node *eth0 = alloc_ifaddr_v4("eth0", 0x1043U, htonl(0x0A00020FU), htonl(0xFFFFFF00U), htonl(0x0A0002FFU));
        if (eth0)
            lo->ifa_.ifa_next = &eth0->ifa_;
    }
    *ifap = &lo->ifa_;
    return 0;
}
void freeifaddrs(struct ifaddrs *ifa)
{
    while (ifa)
    {
        struct ifaddrs *next = ifa->ifa_next;
        free(ifa);
        ifa = next;
    }
}

// end