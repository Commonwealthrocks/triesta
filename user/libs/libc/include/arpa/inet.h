// inet.h
// last updated: 26/12/2026
#pragma once
#include <netinet/in.h>
#ifdef __cplusplus
extern "C"
{
#endif
    char *inet_ntoa(struct in_addr in);
    int inet_aton(const char *cp, struct in_addr *inp);
    int inet_pton(int af, const char *src, void *dst);
    const char *inet_ntop(int af, const void *src, char *dst, socklen_t size);
#ifdef __cplusplus
}
#endif

// end