// sched.h
// last updated: 27/11/2026
#pragma once
#define SCHED_OTHER 0
#define SCHED_FIFO 1
#define SCHED_RR 2
struct sched_param
{
    int sched_priority;
};
#ifdef __cplusplus
extern "C"
{
#endif
    int sched_getcpu(void);
    int sched_yield(void);
    int sched_get_priority_min(int policy);
    int sched_get_priority_max(int policy);
#ifdef __cplusplus
}
#endif

// end