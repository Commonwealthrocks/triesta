// sched.h
// last updated: 17/11/2026
#pragma once
#ifdef __cplusplus
extern "C"
{
#endif
    int sched_getcpu(void);
    int sched_yield(void);
#ifdef __cplusplus
}
#endif

// end