// types.h
// last updated: 26/12/2026
#pragma once
#include <stddef.h>
typedef int pid_t;
typedef long long off_t;
typedef char *caddr_t;
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef unsigned int uint;
#ifndef _SSIZE_T_DEFINED
#define _SSIZE_T_DEFINED
typedef long long ssize_t;
#endif
typedef unsigned long long dev_t;
typedef unsigned long long ino_t;
typedef unsigned long long nlink_t;
typedef long long blksize_t;
typedef long long blkcnt_t;
typedef long long clock_t;
#ifndef _MODE_T_DEFINED
#define _MODE_T_DEFINED
typedef unsigned int mode_t;
#endif
#ifndef _UID_T_DEFINED
#define _UID_T_DEFINED
typedef unsigned int uid_t;
#endif
#ifndef _GID_T_DEFINED
#define _GID_T_DEFINED
typedef unsigned int gid_t;
#endif
#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long long time_t;
#endif
#ifndef _SUSECONDS_T_DEFINED
#define _SUSECONDS_T_DEFINED
typedef long long suseconds_t;
#endif
#ifndef _USECONDS_T_DEFINED
#define _USECONDS_T_DEFINED
typedef unsigned int useconds_t;
#endif
#ifndef _CLOCKID_T_DEFINED
#define _CLOCKID_T_DEFINED
typedef int clockid_t;
#endif
#ifndef FD_SETSIZE
#define FD_SETSIZE 1024
#endif
#ifndef _FD_SET_DEFINED
#define _FD_SET_DEFINED
typedef struct
{
    unsigned long fds_bits[FD_SETSIZE / (8 * sizeof(unsigned long))];
} fd_set;
#define __FD_ELT(d) ((unsigned int)(d) / (8U * sizeof(unsigned long)))
#define __FD_MASK(d) (1UL << ((unsigned int)(d) % (8U * sizeof(unsigned long))))
#define FD_ZERO(set)                                                                              \
    do                                                                                            \
    {                                                                                             \
        fd_set *__s = (set);                                                                      \
        for (unsigned int __i = 0; __i < sizeof(__s->fds_bits) / sizeof(__s->fds_bits[0]); __i++) \
        {                                                                                         \
            __s->fds_bits[__i] = 0;                                                               \
        }                                                                                         \
    } while (0)
#define FD_SET(d, set)                                    \
    do                                                    \
    {                                                     \
        if ((d) >= 0 && (d) < FD_SETSIZE)                 \
        {                                                 \
            (set)->fds_bits[__FD_ELT(d)] |= __FD_MASK(d); \
        }                                                 \
    } while (0)
#define FD_CLR(d, set)                                     \
    do                                                     \
    {                                                      \
        if ((d) >= 0 && (d) < FD_SETSIZE)                  \
        {                                                  \
            (set)->fds_bits[__FD_ELT(d)] &= ~__FD_MASK(d); \
        }                                                  \
    } while (0)
#define FD_ISSET(d, set) (((d) >= 0 && (d) < FD_SETSIZE) ? (((set)->fds_bits[__FD_ELT(d)] & __FD_MASK(d)) != 0) : 0)
#endif

// end