// nameser.h
// last updated: 17/11/2026
#pragma once
#include <stdint.h>
#define PACKETSZ 512
#define MAXDNAME 1025
#define HFIXEDSZ 12
#define QFIXEDSZ 4
#define RRFIXEDSZ 10
#define INT32SZ 4
#define INT16SZ 2
#define C_IN 1
#define C_ANY 255
#define T_A 1
#define T_NS 2
#define T_CNAME 5
#define T_PTR 12
#define T_TXT 16
#define T_AAAA 28
#define T_SSHFP 44
#define T_RRSIG 46
#define T_ANY 255
#define NOERROR 0
#define FORMERR 1
#define SERVFAIL 2
#define NXDOMAIN 3
#define NOTIMP 4
#define REFUSED 5
typedef struct
{
    unsigned id : 16;
    unsigned rd : 1;
    unsigned tc : 1;
    unsigned aa : 1;
    unsigned opcode : 4;
    unsigned qr : 1;
    unsigned rcode : 4;
    unsigned cd : 1;
    unsigned ad : 1;
    unsigned unused : 1;
    unsigned ra : 1;
    unsigned qdcount : 16;
    unsigned ancount : 16;
    unsigned nscount : 16;
    unsigned arcount : 16;
} HEADER;

// end