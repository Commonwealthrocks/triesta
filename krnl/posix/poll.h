// poll.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#define POLLIN 0x0001
#define POLLPRI 0x0002
#define POLLOUT 0x0004
#define POLLERR 0x0008
#define POLLHUP 0x0010
#define POLLNVAL 0x0020
#define POLLRDNORM 0x0040
#define POLLRDBAND 0x0080
#define POLLWRNORM 0x0100
#define POLLWRBAND 0x0200
#ifndef _STRUCT_POLLFD_DEFINED
#define _STRUCT_POLLFD_DEFINED
struct pollfd
{
    int fd;
    i16 events;
    i16 revents;
};
typedef unsigned long nfds_t;
#endif

// end