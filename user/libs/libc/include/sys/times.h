// times.h
// last updated: 20/12/2026
#pragma once
#include <sys/types.h>
#include <time.h>
struct tms
{
    clock_t tms_utime;
    clock_t tms_stime;
    clock_t tms_cutime;
    clock_t tms_cstime;
};
#ifdef __cplusplus
extern "C"
{
#endif
    clock_t times(struct tms *buf);
#ifdef __cplusplus
}
#endif

// end
