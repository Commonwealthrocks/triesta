// semaphore.c
// last updated: 28/11/2026
#include <errno.h>
#include <semaphore.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#define SEM_FUTEX_ARG2(op, val) (((i64)(i32)(val) << 32) | (i64)(u32)(op))
int sem_init(sem_t *sem, int pshared, unsigned int value)
{
    (void)pshared;
    if (!sem || value > (unsigned int)SEM_VALUE_MAX)
    {
        errno = EINVAL;
        return -1;
    }
    __atomic_store_n(&sem->count_, (int)value, __ATOMIC_RELEASE);
    __atomic_store_n(&sem->waiters_, 0, __ATOMIC_RELEASE);
    return 0;
}
int sem_destroy(sem_t *sem)
{
    if (!sem)
    {
        errno = EINVAL;
        return -1;
    }
    return 0;
}
int sem_trywait(sem_t *sem)
{
    if (!sem)
    {
        errno = EINVAL;
        return -1;
    }
    int cur = __atomic_load_n(&sem->count_, __ATOMIC_ACQUIRE);
    while (cur > 0)
    {
        if (__atomic_compare_exchange_n(&sem->count_, &cur, cur - 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return 0;
    }
    errno = EAGAIN;
    return -1;
}
int sem_wait(sem_t *sem)
{
    if (!sem)
    {
        errno = EINVAL;
        return -1;
    }
    for (;;)
    {
        int cur = __atomic_load_n(&sem->count_, __ATOMIC_ACQUIRE);
        if (cur > 0)
        {
            if (__atomic_compare_exchange_n(&sem->count_, &cur, cur - 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                return 0;
            continue;
        }
        __atomic_add_fetch(&sem->waiters_, 1, __ATOMIC_ACQ_REL);
        cur = __atomic_load_n(&sem->count_, __ATOMIC_ACQUIRE);
        if (cur == 0)
            syscall3(SYS_FUTEX, (i64)(uintptr_t)&sem->count_, SEM_FUTEX_ARG2(FUTEX_WAIT, 0), 0);
        __atomic_sub_fetch(&sem->waiters_, 1, __ATOMIC_RELEASE);
    }
}
int sem_post(sem_t *sem)
{
    if (!sem)
    {
        errno = EINVAL;
        return -1;
    }
    int cur = __atomic_load_n(&sem->count_, __ATOMIC_ACQUIRE);
    for (;;)
    {
        if (cur >= SEM_VALUE_MAX)
        {
            errno = EOVERFLOW;
            return -1;
        }
        if (__atomic_compare_exchange_n(&sem->count_, &cur, cur + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            break;
    }
    if (__atomic_load_n(&sem->waiters_, __ATOMIC_ACQUIRE) > 0)
        syscall3(SYS_FUTEX, (i64)(uintptr_t)&sem->count_, SEM_FUTEX_ARG2(FUTEX_WAKE, 1), 0);
    return 0;
}
int sem_getvalue(sem_t *sem, int *sval)
{
    if (!sem || !sval)
    {
        errno = EINVAL;
        return -1;
    }
    *sval = __atomic_load_n(&sem->count_, __ATOMIC_ACQUIRE);
    return 0;
}

// end