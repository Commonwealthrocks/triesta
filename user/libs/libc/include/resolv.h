// resolv.h
// last updated: 17/11/2026
#pragma once
#include <sys/types.h>
#include <netinet/in.h>
#include <arpa/nameser.h>
#define RES_INIT 0x00000001
#define RES_DEBUG 0x00000002
#define RES_USE_EDNS0 0x00100000
struct __res_state
{
    int retrans;
    int retry;
    unsigned long options;
    int nscount;
};
#ifdef __cplusplus
extern "C"
{
#endif
    int res_init(void);
    int res_query(const char *dname, int class, int type, unsigned char *answer, int anslen);
    int dn_expand(const unsigned char *msg, const unsigned char *eomorig, const unsigned char *comp_dn, char *exp_dn, int length);
#ifdef __cplusplus
}
#endif

// end