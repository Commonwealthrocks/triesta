// semaphore.h
// last updated: 26/12/2026
#pragma once
#include <stddef.h>
#include <time.h>
#define SEM_VALUE_MAX 0x7FFFFFFF
#define SEM_FAILED ((sem_t *)0)
typedef struct
{
    volatile int count_;
    volatile int waiters_;
} sem_t;
#ifdef __cplusplus
extern "C"
{
#endif
    int sem_init(sem_t *sem, int pshared, unsigned int value);
    int sem_destroy(sem_t *sem);
    sem_t *sem_open(const char *name, int oflag, ...);
    int sem_close(sem_t *sem);
    int sem_unlink(const char *name);
    int sem_wait(sem_t *sem);
    int sem_trywait(sem_t *sem);
    int sem_timedwait(sem_t *sem, const struct timespec *abs_timeout);
    int sem_clockwait(sem_t *sem, clockid_t clockid, const struct timespec *abs_timeout);
    int sem_post(sem_t *sem);
    int sem_getvalue(sem_t *sem, int *sval);
#ifdef __cplusplus
}
#endif

// end