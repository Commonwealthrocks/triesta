// netdb.h
// last updated: 27/12/2026
#pragma once
#include <sys/socket.h>
struct hostent
{
    char *h_name;       // official name of host
    char **h_aliases;   // alias list
    int h_addrtype;     // host address type
    int h_length;       // length of address
    char **h_addr_list; // list of addresses
};
#define h_addr h_addr_list[0] // for backward compatibility
struct addrinfo
{
    int ai_flags;
    int ai_family;
    int ai_socktype;
    int ai_protocol;
    socklen_t ai_addrlen;
    struct sockaddr *ai_addr;
    char *ai_canonname;
    struct addrinfo *ai_next;
};
#define AI_PASSIVE 0x0001
#define AI_CANONNAME 0x0002
#define AI_NUMERICHOST 0x0004
#define AI_NUMERICSERV 0x0400
#define NI_NUMERICHOST 1
#define NI_NUMERICSERV 2
#define NI_NOFQDN 4
#define NI_NAMEREQD 8
#define NI_DGRAM 16
#define NI_MAXHOST 256
#define NI_MAXSERV 32
#define EAI_BADFLAGS -1
#define EAI_NONAME -2
#define EAI_AGAIN -3
#define EAI_FAIL -4
#define EAI_NODATA -5
#define EAI_FAMILY -6
#define EAI_SOCKTYPE -7
#define EAI_SERVICE -8
#define EAI_MEMORY -10
#define EAI_SYSTEM -11
#define EAI_OVERFLOW -12
#define HOST_NOT_FOUND 1
#define TRY_AGAIN 2
#define NO_RECOVERY 3
#define NO_DATA 4
#define NO_ADDRESS NO_DATA
extern int h_errno;
struct servent
{
    char *s_name;
    char **s_aliases;
    int s_port;
    char *s_proto;
};
struct protoent
{
    char *p_name;
    char **p_aliases;
    int p_proto;
};
#ifdef __cplusplus
extern "C"
{
#endif
    struct hostent *gethostbyname(const char *name);
    struct hostent *gethostbyaddr(const void *addr, socklen_t len, int type);
    const char *hstrerror(int err);
    struct servent *getservbyname(const char *name, const char *proto);
    struct servent *getservbyport(int port, const char *proto);
    struct protoent *getprotobyname(const char *name);
    struct protoent *getprotobynumber(int proto);
    int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res);
    void freeaddrinfo(struct addrinfo *res);
    const char *gai_strerror(int errcode);
    int getnameinfo(const struct sockaddr *addr, socklen_t addrlen, char *host, socklen_t hostlen, char *serv, socklen_t servlen, int flags);
#ifdef __cplusplus
}
#endif

// end