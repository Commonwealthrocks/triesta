// dns.c
// last updated: 26/12/2026
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
#include "tcb.h"
#define DNS_SERVER_IP ((3 << 24) | (2 << 16) | (0 << 8) | 10)
#define DNS_FALLBACK_IP ((8 << 24) | (8 << 16) | (8 << 8) | 8)
struct dns_header
{
    u16 id_;
    u16 flags_;
    u16 q_count_;
    u16 ans_count_;
    u16 auth_count_;
    u16 add_count_;
};
static struct hostent fallback_hostent__;
static char *fallback_addr_list__[2];
static char *dns_empty_aliases__[1] = {NULL};
static u32 fallback_ipv4_addr__;
static char fallback_name__[256];
static void *dns__memset(void *s, int c, usize n)
{
    u8 *p = s;
    while (n--)
        *p++ = (u8)c;
    return s;
}
static const u8 *dns__skip_name(const u8 *rp, const u8 *end)
{
    int jumps = 0;
    while (rp < end)
    {
        u8 b = *rp;
        if (b == 0)
            return rp + 1;
        if ((b & 0xC0) == 0xC0)
        {
            if (rp + 2 > end)
                return NULL;
            return rp + 2;
        }
        if ((b & 0xC0) != 0)
            return NULL;
        rp += 1 + b;
        if (++jumps > 64)
            return NULL;
    }
    return NULL;
}
static bool dns__try_parse_ipv4(const char *name, u32 *out_net_ip)
{
    if (name[0] < '0' || name[0] > '9')
        return false;
    int ip[4] = {0, 0, 0, 0};
    int idx = 0;
    bool has_digit = false;
    for (int i = 0; name[i] != '\0'; i++)
    {
        if (name[i] == '.')
        {
            if (!has_digit || idx >= 3)
                return false;
            idx++;
            has_digit = false;
        }
        else if (name[i] >= '0' && name[i] <= '9')
        {
            ip[idx] = ip[idx] * 10 + (name[i] - '0');
            if (ip[idx] > 255)
                return false;
            has_digit = true;
        }
        else
            return false;
    }
    if (idx != 3 || !has_digit)
        return false;
    u32 host_ip = ((u32)ip[0] << 24) | ((u32)ip[1] << 16) | ((u32)ip[2] << 8) | (u32)ip[3];
    *out_net_ip = htonl(host_ip);
    return true;
}
static struct hostent *dns__fill_hostent(const char *name, u32 net_ip)
{
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    struct hostent *he = tcb ? &tcb->dns_hostent_ : &fallback_hostent__;
    char **alist = tcb ? tcb->dns_addr_list_ : fallback_addr_list__;
    u32 *ip_slot = tcb ? &tcb->dns_ipv4_addr_ : &fallback_ipv4_addr__;
    char *nbuf = tcb ? tcb->dns_name_ : fallback_name__;
    usize nlen = 0;
    while (name && name[nlen] && nlen + 1 < 256)
    {
        nbuf[nlen] = name[nlen];
        nlen++;
    }
    nbuf[nlen] = '\0';
    *ip_slot = net_ip;
    he->h_name = nbuf;
    he->h_aliases = dns_empty_aliases__;
    he->h_addrtype = AF_INET;
    he->h_length = 4;
    alist[0] = (char *)ip_slot;
    alist[1] = NULL;
    he->h_addr_list = alist;
    return he;
}
struct hostent *gethostbyaddr(const void *addr, socklen_t len, int type)
{
    if (!addr || type != AF_INET || len != 4)
    {
        h_errno = NO_RECOVERY;
        return NULL;
    }
    u32 net_ip = 0;
    memcpy(&net_ip, addr, sizeof(net_ip));
    u32 host_ip = ntohl(net_ip);
    if (host_ip == 0x7F000001U)
    {
        h_errno = 0;
        return dns__fill_hostent("localhost", net_ip);
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
             (host_ip >> 24) & 0xFFU,
             (host_ip >> 16) & 0xFFU,
             (host_ip >> 8) & 0xFFU,
             host_ip & 0xFFU);
    h_errno = 0;
    return dns__fill_hostent(buf, net_ip);
}
struct hostent *gethostbyname(const char *name)
{
    if (!name || name[0] == '\0')
        return NULL;
    if (strcmp(name, "localhost") == 0 || strcmp(name, "triesta") == 0)
    {
        h_errno = 0;
        return dns__fill_hostent(name, htonl(0x7F000001U));
    }
    u32 direct_ip = 0;
    if (dns__try_parse_ipv4(name, &direct_ip))
        return dns__fill_hostent(name, direct_ip);
    u8 packet[512];
    dns__memset(packet, 0, sizeof(packet));
    u16 tx_id = 0;
    if (getentropy(&tx_id, sizeof(tx_id)) != 0 || tx_id == 0)
        tx_id = (u16)(syscall0(SYS_TIME) ^ 0xA55A);
    struct dns_header *hdr = (struct dns_header *)packet;
    hdr->id_ = htons(tx_id);
    hdr->flags_ = htons(0x0100);
    hdr->q_count_ = htons(1);
    u8 *qname = packet + sizeof(struct dns_header);
    const u8 *pkt_limit = packet + sizeof(packet) - 6;
    const char *p = name;
    u8 *len_ptr = qname++;
    int label_len = 0;
    while (*p)
    {
        if (qname >= pkt_limit)
            return NULL;
        if (*p == '.')
        {
            if (label_len == 0 || label_len > 63)
                return NULL;
            *len_ptr = (u8)label_len;
            len_ptr = qname++;
            label_len = 0;
        }
        else
        {
            if (label_len >= 63)
                return NULL;
            *qname++ = (u8)*p;
            label_len++;
        }
        p++;
    }
    if (label_len == 0 || label_len > 63)
        return NULL;
    *len_ptr = (u8)label_len;
    *qname++ = 0;
    // QTYPE (A = 1), QCLASS (IN = 1)
    *qname++ = 0;
    *qname++ = 1;
    *qname++ = 0;
    *qname++ = 1;
    int query_len = (int)(qname - packet);
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return NULL;
    struct sockaddr_in dst;
    dns__memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    dst.sin_addr.s_addr = DNS_SERVER_IP;
    if (sendto(fd, packet, (usize)query_len, 0, (const struct sockaddr *)&dst, (socklen_t)sizeof(dst)) < 0)
    {
        close(fd);
        return NULL;
    }
    u64 start_time = (u64)syscall0(SYS_TIME);
    bool is_found = false;
    u32 found_ip = 0;
    u8 reply[512];
    bool has_fallback = false;
    while (((u64)syscall0(SYS_TIME) - start_time) < 300)
    {
        struct sockaddr_in src;
        socklen_t slen = (socklen_t)sizeof(src);
        dns__memset(&src, 0, sizeof(src));
        isize rx = recvfrom(fd, reply, sizeof(reply), MSG_DONTWAIT, (struct sockaddr *)&src, &slen);
        if (rx >= (isize)sizeof(struct dns_header))
        {
            u32 rip = src.sin_addr.s_addr;
            u16 rport = ntohs(src.sin_port);
            if ((rip != DNS_SERVER_IP && (!has_fallback || rip != DNS_FALLBACK_IP)) || rport != 53)
                continue;
            struct dns_header *rhdr = (struct dns_header *)reply;
            u16 rflags = ntohs(rhdr->flags_);
            if (ntohs(rhdr->id_) == tx_id && (rflags & 0x8000) && (rflags & 0x000F) == 0 && ntohs(rhdr->ans_count_) > 0)
            {
                const u8 *end = reply + rx;
                const u8 *rp = reply + sizeof(struct dns_header);
                int qc = ntohs(rhdr->q_count_);
                for (int q = 0; q < qc && rp; q++)
                {
                    rp = dns__skip_name(rp, end);
                    if (!rp || rp + 4 > end)
                    {
                        rp = NULL;
                        break;
                    }
                    rp += 4;
                }
                int ac = ntohs(rhdr->ans_count_);
                for (int i = 0; i < ac && rp && rp < end; i++)
                {
                    rp = dns__skip_name(rp, end);
                    if (!rp || rp + 10 > end)
                        break;
                    u16 rtype = (u16)((rp[0] << 8) | rp[1]);
                    u16 rclass = (u16)((rp[2] << 8) | rp[3]);
                    u16 rdlength = (u16)((rp[8] << 8) | rp[9]);
                    rp += 10;
                    if (rp + rdlength > end)
                        break;
                    if (rtype == 1 && rclass == 1 && rdlength == 4)
                    {
                        found_ip = ((u32)rp[3] << 24) | ((u32)rp[2] << 16) | ((u32)rp[1] << 8) | (u32)rp[0];
                        is_found = true;
                        break;
                    }
                    rp += rdlength;
                }
                if (is_found)
                    break;
            }
        }
        // fall back to public DNS after ~1.5s if SLIRP DNS is silent
        if (!is_found && !has_fallback && ((u64)syscall0(SYS_TIME) - start_time) > 150)
        {
            dst.sin_addr.s_addr = DNS_FALLBACK_IP;
            sendto(fd, packet, (usize)query_len, 0, (const struct sockaddr *)&dst, (socklen_t)sizeof(dst));
            has_fallback = true;
        }
        usleep(10000);
    }
    close(fd);
    return is_found ? dns__fill_hostent(name, found_ip) : NULL;
}
int h_errno = 0;
const char *hstrerror(int err)
{
    switch (err)
    {
    case 0:
        return "Resolver Error 0 (no error)";
    case HOST_NOT_FOUND:
        return "Unknown host";
    case TRY_AGAIN:
        return "Host name lookup failure";
    case NO_RECOVERY:
        return "Unknown server error";
    case NO_DATA:
        return "No address associated with name";
    default:
        return "Unknown resolver error";
    }
}
int res_init(void)
{
    return 0;
}
int res_query(const char *dname, int class, int type, u8 *answer, int anslen)
{
    (void)dname;
    (void)class;
    (void)type;
    (void)answer;
    (void)anslen;
    h_errno = HOST_NOT_FOUND;
    return -1;
}
int dn_expand(const u8 *msg, const u8 *eomorig, const u8 *comp_dn, char *exp_dn, int length)
{
    (void)msg;
    (void)eomorig;
    (void)comp_dn;
    (void)exp_dn;
    (void)length;
    return -1;
}

// end