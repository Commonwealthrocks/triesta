// random.h
// last updated: 17/11/2026
#pragma once
#include <stddef.h>
#include <sys/types.h>
#define GRND_NONBLOCK 0x0001
#define GRND_RANDOM 0x0002
#define GRND_INSECURE 0x0004
#ifdef __cplusplus
extern "C"
{
#endif
    ssize_t getrandom(void *buf, size_t buflen, unsigned int flags);
    int getentropy(void *buffer, size_t length);
#ifdef __cplusplus
}
#endif

// end