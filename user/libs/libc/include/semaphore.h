// semaphore.h
// last updated: 28/11/2026
#pragma once
#include <stddef.h>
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
    int sem_wait(sem_t *sem);
    int sem_trywait(sem_t *sem);
    int sem_post(sem_t *sem);
    int sem_getvalue(sem_t *sem, int *sval);
#ifdef __cplusplus
}
#endif

// end