// pthread.c
// last updated: 27/12/2026
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include "tcb.h"
extern void __libc_malloc_atfork_prepare(void);
extern void __libc_malloc_atfork_parent(void);
extern void __libc_malloc_atfork_child(void);
extern void __libc_stdio_atfork_prepare(void);
extern void __libc_stdio_atfork_parent(void);
extern void __libc_stdio_atfork_child(void);
extern void __libc_env_atfork_prepare(void);
extern void __libc_env_atfork_parent(void);
extern void __libc_env_atfork_child(void);
extern void __libc_fd_path_atfork_prepare(void);
extern void __libc_fd_path_atfork_parent(void);
extern void __libc_fd_path_atfork_child(void);
#define PTHREAD_DEFAULT_STACK (2UL * 1024UL * 1024UL)
#define PTHREAD_GUARD_SIZE 4096UL
#define FUTEX_ARG2(op, val) (((i64)(i32)(val) << 32) | (i64)(u32)(op))
struct pthread_key_slot
{
    bool is_in_use_;
    u32 gen_;
    void (*destructor_)(void *);
};
static struct pthread_key_slot keys__[TRIESTA_MAX_PTHREAD_KEYS];
static pthread_mutex_t key_lock__ = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t reap_lock__ = PTHREAD_MUTEX_INITIALIZER;
static struct __triesta_tcb *reap_head__ = NULL;
static void reap_detached_zombies(void)
{
    pthread_mutex_lock(&reap_lock__);
    struct __triesta_tcb *prev = NULL;
    struct __triesta_tcb *curr = reap_head__;
    while (curr)
    {
        struct __triesta_tcb *nxt = curr->reap_next_;
        if (__atomic_load_n(&curr->join_futex_, __ATOMIC_ACQUIRE) == 0)
        {
            if (prev)
                prev->reap_next_ = nxt;
            else
                reap_head__ = nxt;
            void *base = curr->stack_map_base_;
            usize len = curr->stack_map_len_;
            curr = nxt;
            if (base && len)
                munmap(base, len);
        }
        else
        {
            prev = curr;
            curr = nxt;
        }
    }
    pthread_mutex_unlock(&reap_lock__);
}
static int futex_wait_raw(volatile int *uaddr, int expected, u64 timeout_ns)
{
    i64 rc = syscall3(SYS_FUTEX, (i64)(uintptr_t)uaddr, FUTEX_ARG2(FUTEX_WAIT, expected), (i64)timeout_ns);
    if (rc < 0)
        return (int)(-rc);
    return 0;
}
static void futex_wake_raw(volatile int *uaddr, int max_wake)
{
    syscall3(SYS_FUTEX, (i64)(uintptr_t)uaddr, FUTEX_ARG2(FUTEX_WAKE, max_wake), 0);
}
pthread_t pthread_self(void)
{
    return (pthread_t)(uintptr_t)__libc_cur_tcb();
}
int pthread_equal(pthread_t t1, pthread_t t2)
{
    return t1 == t2;
}
int pthread_once(pthread_once_t *once_control, void (*init_routine)(void))
{
    if (!once_control || !init_routine)
        return EINVAL;
    if (__atomic_load_n(once_control, __ATOMIC_ACQUIRE) == 2)
        return 0;
    int expected = 0;
    if (__atomic_compare_exchange_n(once_control, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        init_routine();
        __atomic_store_n(once_control, 2, __ATOMIC_RELEASE);
        futex_wake_raw((volatile int *)once_control, 0x7FFFFFFF);
        return 0;
    }
    while (__atomic_load_n(once_control, __ATOMIC_ACQUIRE) != 2)
    {
        int cur = __atomic_load_n(once_control, __ATOMIC_ACQUIRE);
        if (cur == 1)
            futex_wait_raw((volatile int *)once_control, 1, 0);
    }
    return 0;
}
int pthread_mutexattr_init(pthread_mutexattr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->type = PTHREAD_MUTEX_DEFAULT;
    attr->pshared = PTHREAD_PROCESS_PRIVATE;
    attr->protocol = PTHREAD_PRIO_NONE;
    return 0;
}
int pthread_mutexattr_destroy(pthread_mutexattr_t *attr)
{
    (void)attr;
    return 0;
}
int pthread_mutexattr_settype(pthread_mutexattr_t *attr, int type)
{
    if (!attr || (type != PTHREAD_MUTEX_NORMAL && type != PTHREAD_MUTEX_RECURSIVE && type != PTHREAD_MUTEX_ERRORCHECK))
        return EINVAL;
    attr->type = type;
    return 0;
}
int pthread_mutexattr_gettype(const pthread_mutexattr_t *attr, int *type)
{
    if (!attr || !type)
        return EINVAL;
    *type = attr->type;
    return 0;
}
int pthread_mutexattr_setpshared(pthread_mutexattr_t *attr, int pshared)
{
    if (!attr || (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED))
        return EINVAL;
    attr->pshared = pshared;
    return 0;
}
int pthread_mutexattr_getpshared(const pthread_mutexattr_t *attr, int *pshared)
{
    if (!attr || !pshared)
        return EINVAL;
    *pshared = attr->pshared;
    return 0;
}
int pthread_mutexattr_setprotocol(pthread_mutexattr_t *attr, int protocol)
{
    if (!attr || (protocol != PTHREAD_PRIO_NONE && protocol != PTHREAD_PRIO_INHERIT && protocol != PTHREAD_PRIO_PROTECT))
        return EINVAL;
    attr->protocol = protocol;
    return 0;
}
int pthread_mutexattr_getprotocol(const pthread_mutexattr_t *attr, int *protocol)
{
    if (!attr || !protocol)
        return EINVAL;
    *protocol = attr->protocol;
    return 0;
}
int pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr)
{
    if (!mutex)
        return EINVAL;
    mutex->locked = 0;
    mutex->type = attr ? attr->type : PTHREAD_MUTEX_DEFAULT;
    mutex->recursive_depth = 0;
    mutex->owner = 0;
    return 0;
}
int pthread_mutex_destroy(pthread_mutex_t *mutex)
{
    if (!mutex)
        return EINVAL;
    if (__atomic_load_n(&mutex->locked, __ATOMIC_ACQUIRE) != 0)
        return EBUSY;
    return 0;
}
int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    if (!mutex)
        return EINVAL;
    pthread_t self = pthread_self();
    if (mutex->type != PTHREAD_MUTEX_NORMAL &&
        __atomic_load_n(&mutex->locked, __ATOMIC_ACQUIRE) != 0 &&
        __atomic_load_n(&mutex->owner, __ATOMIC_RELAXED) == self)
    {
        if (mutex->type == PTHREAD_MUTEX_RECURSIVE)
        {
            mutex->recursive_depth++;
            return 0;
        }
        if (mutex->type == PTHREAD_MUTEX_ERRORCHECK)
            return EDEADLK;
    }
    int c = __sync_val_compare_and_swap(&mutex->locked, 0, 1);
    if (c != 0)
    {
        if (c != 2)
            c = __atomic_exchange_n(&mutex->locked, 2, __ATOMIC_ACQUIRE);
        while (c != 0)
        {
            futex_wait_raw(&mutex->locked, 2, 0);
            c = __atomic_exchange_n(&mutex->locked, 2, __ATOMIC_ACQUIRE);
        }
    }
    __atomic_store_n(&mutex->owner, self, __ATOMIC_RELAXED);
    mutex->recursive_depth = 1;
    return 0;
}
int pthread_mutex_trylock(pthread_mutex_t *mutex)
{
    if (!mutex)
        return EINVAL;
    pthread_t self = pthread_self();
    if (mutex->type == PTHREAD_MUTEX_RECURSIVE &&
        __atomic_load_n(&mutex->locked, __ATOMIC_ACQUIRE) != 0 &&
        __atomic_load_n(&mutex->owner, __ATOMIC_RELAXED) == self)
    {
        mutex->recursive_depth++;
        return 0;
    }
    if (__sync_val_compare_and_swap(&mutex->locked, 0, 1) == 0)
    {
        __atomic_store_n(&mutex->owner, self, __ATOMIC_RELAXED);
        mutex->recursive_depth = 1;
        return 0;
    }
    return EBUSY;
}
int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    if (!mutex)
        return EINVAL;
    pthread_t self = pthread_self();
    if ((mutex->type == PTHREAD_MUTEX_ERRORCHECK || mutex->type == PTHREAD_MUTEX_RECURSIVE) &&
        (__atomic_load_n(&mutex->locked, __ATOMIC_ACQUIRE) == 0 ||
         __atomic_load_n(&mutex->owner, __ATOMIC_RELAXED) != self))
        return EPERM;
    if (mutex->type == PTHREAD_MUTEX_RECURSIVE && mutex->recursive_depth > 1)
    {
        mutex->recursive_depth--;
        return 0;
    }
    mutex->recursive_depth = 0;
    __atomic_store_n(&mutex->owner, 0, __ATOMIC_RELAXED);
    if (__atomic_exchange_n(&mutex->locked, 0, __ATOMIC_RELEASE) > 1)
        futex_wake_raw(&mutex->locked, 1);
    return 0;
}
int pthread_condattr_init(pthread_condattr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->pshared = 0;
    return 0;
}
int pthread_condattr_destroy(pthread_condattr_t *attr)
{
    (void)attr;
    return 0;
}
int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr)
{
    if (!cond)
        return EINVAL;
    int clk = attr ? ((attr->pshared >> 8) & 0xFF) : CLOCK_REALTIME;
    cond->seq = (clk == CLOCK_MONOTONIC) ? 1 : 0;
    return 0;
}
int pthread_cond_destroy(pthread_cond_t *cond)
{
    (void)cond;
    return 0;
}
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
    if (!cond || !mutex)
        return EINVAL;
    int seq = __atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE);
    int saved_depth = mutex->recursive_depth;
    if (saved_depth < 1)
        saved_depth = 1;
    mutex->recursive_depth = 1;
    pthread_mutex_unlock(mutex);
    while (__atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE) == seq)
    {
        int r = futex_wait_raw(&cond->seq, seq, 0);
        if (r == EAGAIN || __atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE) != seq)
            break;
    }
    pthread_mutex_lock(mutex);
    mutex->recursive_depth = saved_depth;
    return 0;
}
int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *abstime)
{
    if (!cond || !mutex || !abstime)
        return EINVAL;
    if (abstime->tv_nsec < 0 || abstime->tv_nsec >= 1000000000L)
        return EINVAL;
    int seq = __atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE);
    int saved_depth = mutex->recursive_depth;
    if (saved_depth < 1)
        saved_depth = 1;
    mutex->recursive_depth = 1;
    pthread_mutex_unlock(mutex);
    int rc = 0;
    for (;;)
    {
        if (__atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE) != seq)
            break;
        struct timespec now;
        clockid_t clk = (seq & 1) ? CLOCK_MONOTONIC : CLOCK_REALTIME;
        if (clock_gettime(clk, &now) != 0)
        {
            rc = EINVAL;
            break;
        }
        i64 sec_diff = (i64)abstime->tv_sec - (i64)now.tv_sec;
        i64 nsec_diff = (i64)abstime->tv_nsec - (i64)now.tv_nsec;
        if (nsec_diff < 0)
        {
            sec_diff--;
            nsec_diff += 1000000000L;
        }
        if (sec_diff < 0 || (sec_diff == 0 && nsec_diff == 0))
        {
            rc = ETIMEDOUT;
            break;
        }
        bool is_capped = (sec_diff > 3600);
        u64 wait_ns = is_capped ? (3600ULL * 1000000000ULL) : ((u64)sec_diff * 1000000000ULL + (u64)nsec_diff);
        int fr = futex_wait_raw(&cond->seq, seq, wait_ns);
        if (fr == ETIMEDOUT)
        {
            if (is_capped)
                continue;
            rc = ETIMEDOUT;
            break;
        }
        if (fr == EAGAIN || __atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE) != seq)
            break;
    }
    pthread_mutex_lock(mutex);
    mutex->recursive_depth = saved_depth;
    return rc;
}
int pthread_cond_signal(pthread_cond_t *cond)
{
    if (!cond)
        return EINVAL;
    __atomic_add_fetch(&cond->seq, 2, __ATOMIC_RELEASE);
    futex_wake_raw(&cond->seq, 1);
    return 0;
}
int pthread_cond_broadcast(pthread_cond_t *cond)
{
    if (!cond)
        return EINVAL;
    __atomic_add_fetch(&cond->seq, 2, __ATOMIC_RELEASE);
    futex_wake_raw(&cond->seq, 0x7FFFFFFF);
    return 0;
}
int pthread_rwlock_init(pthread_rwlock_t *rwlock, const pthread_rwlockattr_t *attr)
{
    (void)attr;
    if (!rwlock)
        return EINVAL;
    rwlock->readers = 0;
    rwlock->writer = 0;
    return 0;
}
int pthread_rwlock_destroy(pthread_rwlock_t *rwlock)
{
    (void)rwlock;
    return 0;
}
int pthread_rwlock_rdlock(pthread_rwlock_t *rwlock)
{
    if (!rwlock)
        return EINVAL;
    for (;;)
    {
        int w = __atomic_load_n(&rwlock->writer, __ATOMIC_ACQUIRE);
        if (w > 0)
        {
            futex_wait_raw(&rwlock->writer, w, 0);
            continue;
        }
        int c = __atomic_load_n(&rwlock->readers, __ATOMIC_ACQUIRE);
        if (c < 0)
        {
            futex_wait_raw(&rwlock->readers, c, 0);
            continue;
        }
        if (__atomic_compare_exchange_n(&rwlock->readers, &c, c + 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            return 0;
    }
}
int pthread_rwlock_tryrdlock(pthread_rwlock_t *rwlock)
{
    if (!rwlock)
        return EINVAL;
    if (__atomic_load_n(&rwlock->writer, __ATOMIC_ACQUIRE) > 0)
        return EBUSY;
    int c = __atomic_load_n(&rwlock->readers, __ATOMIC_ACQUIRE);
    while (c >= 0)
    {
        if (__atomic_compare_exchange_n(&rwlock->readers, &c, c + 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            return 0;
    }
    return EBUSY;
}
int pthread_rwlock_wrlock(pthread_rwlock_t *rwlock)
{
    if (!rwlock)
        return EINVAL;
    __atomic_add_fetch(&rwlock->writer, 1, __ATOMIC_ACQ_REL);
    for (;;)
    {
        int expected = 0;
        if (__atomic_compare_exchange_n(&rwlock->readers, &expected, -1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        {
            __atomic_sub_fetch(&rwlock->writer, 1, __ATOMIC_RELEASE);
            return 0;
        }
        futex_wait_raw(&rwlock->readers, expected, 0);
    }
}
int pthread_rwlock_trywrlock(pthread_rwlock_t *rwlock)
{
    if (!rwlock)
        return EINVAL;
    int expected = 0;
    if (__atomic_compare_exchange_n(&rwlock->readers, &expected, -1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        return 0;
    return EBUSY;
}
int pthread_condattr_setclock(pthread_condattr_t *attr, clockid_t clock_id)
{
    if (!attr)
        return EINVAL;
    if (clock_id != CLOCK_REALTIME && clock_id != CLOCK_MONOTONIC)
        return EINVAL;
    attr->pshared = (attr->pshared & 0xFF) | ((clock_id & 0xFF) << 8);
    return 0;
}
int pthread_condattr_getclock(const pthread_condattr_t *attr, clockid_t *clock_id)
{
    if (!attr || !clock_id)
        return EINVAL;
    *clock_id = (clockid_t)((attr->pshared >> 8) & 0xFF);
    return 0;
}
int pthread_condattr_setpshared(pthread_condattr_t *attr, int pshared)
{
    if (!attr || (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED))
        return EINVAL;
    attr->pshared = (attr->pshared & ~0xFF) | (pshared & 0xFF);
    return 0;
}
int pthread_condattr_getpshared(const pthread_condattr_t *attr, int *pshared)
{
    if (!attr || !pshared)
        return EINVAL;
    *pshared = attr->pshared & 0xFF;
    return 0;
}
int pthread_rwlockattr_init(pthread_rwlockattr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->pshared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}
int pthread_rwlockattr_destroy(pthread_rwlockattr_t *attr)
{
    if (!attr)
        return EINVAL;
    return 0;
}
int pthread_rwlockattr_setpshared(pthread_rwlockattr_t *attr, int pshared)
{
    if (!attr || (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED))
        return EINVAL;
    attr->pshared = pshared;
    return 0;
}
int pthread_rwlockattr_getpshared(const pthread_rwlockattr_t *attr, int *pshared)
{
    if (!attr || !pshared)
        return EINVAL;
    *pshared = attr->pshared;
    return 0;
}
int pthread_spin_init(pthread_spinlock_t *lock, int pshared)
{
    (void)pshared;
    if (!lock)
        return EINVAL;
    __atomic_store_n(lock, 0, __ATOMIC_RELAXED);
    return 0;
}
int pthread_spin_destroy(pthread_spinlock_t *lock)
{
    if (!lock)
        return EINVAL;
    return 0;
}
int pthread_spin_lock(pthread_spinlock_t *lock)
{
    if (!lock)
        return EINVAL;
    while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) != 0)
        while (__atomic_load_n(lock, __ATOMIC_RELAXED) != 0)
            __asm__ __volatile__("pause");
    return 0;
}
int pthread_spin_trylock(pthread_spinlock_t *lock)
{
    if (!lock)
        return EINVAL;
    if (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) == 0)
        return 0;
    return EBUSY;
}
int pthread_spin_unlock(pthread_spinlock_t *lock)
{
    if (!lock)
        return EINVAL;
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
    return 0;
}
int pthread_barrierattr_init(pthread_barrierattr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->pshared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}
int pthread_barrierattr_destroy(pthread_barrierattr_t *attr)
{
    if (!attr)
        return EINVAL;
    return 0;
}
int pthread_barrierattr_setpshared(pthread_barrierattr_t *attr, int pshared)
{
    if (!attr || (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED))
        return EINVAL;
    attr->pshared = pshared;
    return 0;
}
int pthread_barrierattr_getpshared(const pthread_barrierattr_t *attr, int *pshared)
{
    if (!attr || !pshared)
        return EINVAL;
    *pshared = attr->pshared;
    return 0;
}
int pthread_barrier_init(pthread_barrier_t *barrier, const pthread_barrierattr_t *attr, unsigned count)
{
    (void)attr;
    if (!barrier || count == 0 || count > 0x7FFFFFFFU)
        return EINVAL;
    barrier->count = (int)count;
    barrier->waiting = 0;
    barrier->phase = 0;
    barrier->lock = 0;
    return 0;
}
int pthread_barrier_destroy(pthread_barrier_t *barrier)
{
    if (!barrier)
        return EINVAL;
    if (__atomic_load_n(&barrier->waiting, __ATOMIC_ACQUIRE) != 0)
        return EBUSY;
    return 0;
}
int pthread_barrier_wait(pthread_barrier_t *barrier)
{
    if (!barrier || barrier->count <= 0)
        return EINVAL;
    pthread_spin_lock(&barrier->lock);
    int phase = barrier->phase;
    barrier->waiting++;
    if (barrier->waiting >= barrier->count)
    {
        barrier->waiting = 0;
        __atomic_store_n(&barrier->phase, phase + 1, __ATOMIC_RELEASE);
        pthread_spin_unlock(&barrier->lock);
        futex_wake_raw(&barrier->phase, 0x7FFFFFFF);
        return PTHREAD_BARRIER_SERIAL_THREAD;
    }
    pthread_spin_unlock(&barrier->lock);
    while (__atomic_load_n(&barrier->phase, __ATOMIC_ACQUIRE) == phase)
        futex_wait_raw(&barrier->phase, phase, 0);
    return 0;
}
int pthread_attr_init(pthread_attr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->detachstate = PTHREAD_CREATE_JOINABLE;
    attr->stacksize = PTHREAD_DEFAULT_STACK;
    attr->guardsize = PTHREAD_GUARD_SIZE;
    return 0;
}
int pthread_attr_destroy(pthread_attr_t *attr)
{
    if (!attr)
        return EINVAL;
    return 0;
}
int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate)
{
    if (!attr || (detachstate != PTHREAD_CREATE_JOINABLE && detachstate != PTHREAD_CREATE_DETACHED))
        return EINVAL;
    attr->detachstate = detachstate;
    return 0;
}
int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *detachstate)
{
    if (!attr || !detachstate)
        return EINVAL;
    *detachstate = attr->detachstate;
    return 0;
}
int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stacksize)
{
    if (!attr || stacksize < PTHREAD_STACK_MIN)
        return EINVAL;
    attr->stacksize = stacksize;
    return 0;
}
int pthread_attr_getstacksize(const pthread_attr_t *attr, size_t *stacksize)
{
    if (!attr || !stacksize)
        return EINVAL;
    *stacksize = attr->stacksize;
    return 0;
}
int pthread_attr_setguardsize(pthread_attr_t *attr, size_t guardsize)
{
    if (!attr)
        return EINVAL;
    attr->guardsize = guardsize;
    return 0;
}
int pthread_attr_getguardsize(const pthread_attr_t *attr, size_t *guardsize)
{
    if (!attr || !guardsize)
        return EINVAL;
    *guardsize = attr->guardsize;
    return 0;
}
int pthread_rwlock_unlock(pthread_rwlock_t *rwlock)
{
    if (!rwlock)
        return EINVAL;
    int cur = __atomic_load_n(&rwlock->readers, __ATOMIC_RELAXED);
    if (cur == -1)
    {
        __atomic_store_n(&rwlock->readers, 0, __ATOMIC_RELEASE);
        futex_wake_raw(&rwlock->readers, 0x7FFFFFFF);
        futex_wake_raw(&rwlock->writer, 0x7FFFFFFF);
        return 0;
    }
    if (cur <= 0)
        return EPERM;
    if (__atomic_sub_fetch(&rwlock->readers, 1, __ATOMIC_RELEASE) == 0)
        futex_wake_raw(&rwlock->readers, 0x7FFFFFFF);
    return 0;
}
int pthread_key_create(pthread_key_t *key, void (*destructor)(void *))
{
    if (!key)
        return EINVAL;
    pthread_mutex_lock(&key_lock__);
    for (pthread_key_t i = 0; i < TRIESTA_MAX_PTHREAD_KEYS; i++)
    {
        if (!keys__[i].is_in_use_)
        {
            u32 next_gen = keys__[i].gen_ + 1U;
            if (next_gen == 0U)
                next_gen = 1U;
            keys__[i].gen_ = next_gen;
            keys__[i].destructor_ = destructor;
            __atomic_store_n(&keys__[i].is_in_use_, true, __ATOMIC_RELEASE);
            *key = i;
            pthread_mutex_unlock(&key_lock__);
            return 0;
        }
    }
    pthread_mutex_unlock(&key_lock__);
    return EAGAIN;
}
int pthread_key_delete(pthread_key_t key)
{
    if (key >= TRIESTA_MAX_PTHREAD_KEYS)
        return EINVAL;
    pthread_mutex_lock(&key_lock__);
    if (!keys__[key].is_in_use_)
    {
        pthread_mutex_unlock(&key_lock__);
        return EINVAL;
    }
    __atomic_store_n(&keys__[key].is_in_use_, false, __ATOMIC_RELEASE);
    keys__[key].destructor_ = NULL;
    pthread_mutex_unlock(&key_lock__);
    return 0;
}
void *pthread_getspecific(pthread_key_t key)
{
    if (key >= TRIESTA_MAX_PTHREAD_KEYS || !__atomic_load_n(&keys__[key].is_in_use_, __ATOMIC_ACQUIRE))
        return NULL;
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    u32 cur_gen = __atomic_load_n(&keys__[key].gen_, __ATOMIC_ACQUIRE);
    if (tcb->tls_key_gen_[key] != cur_gen)
        return NULL;
    return tcb->tls_keys_[key];
}
int pthread_setspecific(pthread_key_t key, const void *value)
{
    if (key >= TRIESTA_MAX_PTHREAD_KEYS || !__atomic_load_n(&keys__[key].is_in_use_, __ATOMIC_ACQUIRE))
        return EINVAL;
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    u32 cur_gen = __atomic_load_n(&keys__[key].gen_, __ATOMIC_ACQUIRE);
    tcb->tls_key_gen_[key] = cur_gen;
    tcb->tls_keys_[key] = (void *)(uintptr_t)value;
    return 0;
}
void __pthread_cleanup_push(struct __pthread_cleanup_node *node, void (*routine)(void *), void *arg)
{
    if (!node)
        return;
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    node->routine_ = routine;
    node->arg_ = arg;
    node->prev_ = tcb->cleanup_head_;
    tcb->cleanup_head_ = node;
}
void __pthread_cleanup_pop(struct __pthread_cleanup_node *node, int execute)
{
    if (!node)
        return;
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    if (tcb->cleanup_head_ == node)
        tcb->cleanup_head_ = node->prev_;
    if (execute && node->routine_)
        node->routine_(node->arg_);
}
static void run_cleanup_handlers(struct __triesta_tcb *tcb)
{
    while (tcb->cleanup_head_)
    {
        struct __pthread_cleanup_node *node = tcb->cleanup_head_;
        tcb->cleanup_head_ = node->prev_;
        if (node->routine_)
            node->routine_(node->arg_);
    }
}
static void run_tls_destructors(struct __triesta_tcb *tcb)
{
    for (int pass = 0; pass < PTHREAD_DESTRUCTOR_ITERATIONS; pass++)
    {
        bool is_any = false;
        for (int i = 0; i < TRIESTA_MAX_PTHREAD_KEYS; i++)
        {
            void *val = tcb->tls_keys_[i];
            if (!val)
                continue;
            void (*dtor)(void *) = NULL;
            pthread_mutex_lock(&key_lock__);
            if (keys__[i].is_in_use_ && tcb->tls_key_gen_[i] == keys__[i].gen_)
                dtor = keys__[i].destructor_;
            pthread_mutex_unlock(&key_lock__);
            if (dtor)
            {
                tcb->tls_keys_[i] = NULL;
                is_any = true;
                dtor(val);
            }
        }
        if (!is_any)
            break;
    }
}
static void pthread_trampoline(void *arg)
{
    struct __triesta_tcb *tcb = (struct __triesta_tcb *)arg;
    tcb->tid_ = (int)syscall0(SYS_GETTID);
    void *ret = tcb->start_fn_(tcb->start_arg_);
    pthread_exit(ret);
}
int pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start_routine)(void *), void *arg)
{
    if (!thread || !start_routine)
        return EINVAL;
    reap_detached_zombies();
    usize stack_sz = (attr && attr->stacksize >= 16384UL) ? attr->stacksize : PTHREAD_DEFAULT_STACK;
    stack_sz = (stack_sz + 4095UL) & ~4095UL;
    if (stack_sz > 64UL * 1024UL * 1024UL)
        return EINVAL;
    u64 pt_img = 0;
    usize pt_filesz = 0;
    usize pt_memsz = 0;
    usize pt_align = 1;
    __libc_pt_tls_info(&pt_img, &pt_filesz, &pt_memsz, &pt_align);
    if (pt_align == 0 || pt_align > 4096UL || (pt_align & (pt_align - 1UL)) != 0)
        pt_align = 16;
    usize aligned_tls = (pt_memsz + pt_align - 1UL) & ~(pt_align - 1UL);
    usize tcb_align = (pt_align < 16) ? 16 : pt_align;
    usize tls_total = (aligned_tls + tcb_align + 64UL + sizeof(struct __triesta_tcb) + 4095UL) & ~4095UL;
    usize total_len = PTHREAD_GUARD_SIZE + stack_sz + tls_total;
    void *map = mmap(NULL, total_len, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (map == MAP_FAILED)
        return EAGAIN;
    if (mprotect(map, PTHREAD_GUARD_SIZE, PROT_NONE) != 0)
    {
        munmap(map, total_len);
        return EAGAIN;
    }
    u8 *stack_low = (u8 *)map + PTHREAD_GUARD_SIZE;
    u8 *stack_top = stack_low + stack_sz;
    u8 *tls_region = stack_top;
    uintptr_t fs_addr = ((uintptr_t)(tls_region + aligned_tls) + (tcb_align - 1UL)) & ~(uintptr_t)(tcb_align - 1UL);
    u8 *fs_ptr = (u8 *)fs_addr;
    if (aligned_tls > 0 && pt_img && pt_filesz > 0)
        memcpy(fs_ptr - aligned_tls, (const void *)(uintptr_t)pt_img, pt_filesz);
    struct __triesta_tcb *tcb = (struct __triesta_tcb *)(fs_ptr + 64);
    memset(tcb, 0, sizeof(*tcb));
    tcb->detached_ = (attr && attr->detachstate == PTHREAD_CREATE_DETACHED) ? 1 : 0;
    tcb->join_futex_ = 1;
    tcb->start_fn_ = start_routine;
    tcb->start_arg_ = arg;
    tcb->stack_map_base_ = map;
    tcb->stack_map_len_ = total_len;
    __libc_set_tls_box((u64 *)fs_ptr, tcb);
    struct sys_thread_args sargs;
    sargs.entry = (unsigned long long)(uintptr_t)pthread_trampoline;
    sargs.arg = (unsigned long long)(uintptr_t)tcb;
    sargs.stack_top = (unsigned long long)(uintptr_t)stack_top;
    sargs.tls_base = (unsigned long long)(uintptr_t)fs_ptr;
    sargs.tid_futex = &tcb->join_futex_;
    i64 rc = syscall1(SYS_THREAD_CREATE, (i64)(uintptr_t)&sargs);
    if (rc < 0)
    {
        munmap(map, total_len);
        return (int)(-rc);
    }
    __atomic_store_n(&tcb->tid_, (int)rc, __ATOMIC_RELEASE);
    *thread = (pthread_t)(uintptr_t)tcb;
    return 0;
}
int pthread_join(pthread_t thread, void **retval)
{
    if (!thread)
        return EINVAL;
    struct __triesta_tcb *tcb = (struct __triesta_tcb *)(uintptr_t)thread;
    if (tcb == __libc_cur_tcb())
        return EDEADLK;
    int expected = 0;
    if (!__atomic_compare_exchange_n(&tcb->detached_, &expected, 2, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return EINVAL;
    for (;;)
    {
        int cur = __atomic_load_n(&tcb->join_futex_, __ATOMIC_ACQUIRE);
        if (cur == 0)
            break;
        futex_wait_raw(&tcb->join_futex_, cur, 0);
    }
    if (retval)
        *retval = tcb->retval_;
    void *base = tcb->stack_map_base_;
    usize len = tcb->stack_map_len_;
    if (base && len)
        munmap(base, len);
    reap_detached_zombies();
    return 0;
}
int pthread_detach(pthread_t thread)
{
    if (!thread)
        return EINVAL;
    struct __triesta_tcb *tcb = (struct __triesta_tcb *)(uintptr_t)thread;
    pthread_mutex_lock(&reap_lock__);
    int expected = 0;
    if (!__atomic_compare_exchange_n(&tcb->detached_, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        pthread_mutex_unlock(&reap_lock__);
        return EINVAL;
    }
    if (__atomic_load_n(&tcb->join_futex_, __ATOMIC_ACQUIRE) == 0)
    {
        void *base = tcb->stack_map_base_;
        usize len = tcb->stack_map_len_;
        pthread_mutex_unlock(&reap_lock__);
        if (base && len)
            munmap(base, len);
        return 0;
    }
    bool is_already = false;
    for (struct __triesta_tcb *c = reap_head__; c; c = c->reap_next_)
    {
        if (c == tcb)
        {
            is_already = true;
            break;
        }
    }
    if (!is_already)
    {
        tcb->reap_next_ = reap_head__;
        reap_head__ = tcb;
    }
    pthread_mutex_unlock(&reap_lock__);
    return 0;
}
#define PTHREAD_CANCEL_SIG 30
static pthread_once_t cancel_sig_once__ = PTHREAD_ONCE_INIT;
static void cancel_sig_handler(int sig)
{
    (void)sig;
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    if (__atomic_load_n(&tcb->cancel_pending_, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&tcb->cancel_state_, __ATOMIC_ACQUIRE) == PTHREAD_CANCEL_ENABLE &&
        __atomic_load_n(&tcb->cancel_type_, __ATOMIC_ACQUIRE) == PTHREAD_CANCEL_ASYNCHRONOUS)
    {
        pthread_exit(PTHREAD_CANCELED);
    }
}
static void init_cancel_signal(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = cancel_sig_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(PTHREAD_CANCEL_SIG, &sa, NULL);
}
int pthread_cancel(pthread_t thread)
{
    if (!thread)
        return ESRCH;
    struct __triesta_tcb *tcb = (struct __triesta_tcb *)(uintptr_t)thread;
    if (tcb->stack_map_base_ && __atomic_load_n(&tcb->join_futex_, __ATOMIC_ACQUIRE) == 0)
        return ESRCH;
    __atomic_store_n(&tcb->cancel_pending_, 1, __ATOMIC_RELEASE);
    if (tcb == __libc_cur_tcb())
    {
        if (__atomic_load_n(&tcb->cancel_state_, __ATOMIC_ACQUIRE) == PTHREAD_CANCEL_ENABLE &&
            __atomic_load_n(&tcb->cancel_type_, __ATOMIC_ACQUIRE) == PTHREAD_CANCEL_ASYNCHRONOUS)
            pthread_exit(PTHREAD_CANCELED);
        return 0;
    }
    pthread_once(&cancel_sig_once__, init_cancel_signal);
    int tid = __atomic_load_n(&tcb->tid_, __ATOMIC_ACQUIRE);
    int tgid = (int)syscall0(SYS_GETPID);
    if (tid <= 0)
        tid = tgid;
    i64 rc = syscall3(SYS_TGKILL, (i64)tgid, (i64)tid, (i64)PTHREAD_CANCEL_SIG);
    if (rc < 0 && rc != -ESRCH)
        return (int)(-rc);
    return 0;
}
int pthread_kill(pthread_t thread, int sig)
{
    if (!thread)
        return ESRCH;
    if (sig < 0 || sig >= 64)
        return EINVAL;
    struct __triesta_tcb *tcb = (struct __triesta_tcb *)(uintptr_t)thread;
    if (sig == 0)
        return (tcb->stack_map_base_ && __atomic_load_n(&tcb->join_futex_, __ATOMIC_ACQUIRE) == 0) ? ESRCH : 0;
    int tid = __atomic_load_n(&tcb->tid_, __ATOMIC_ACQUIRE);
    int tgid = (int)syscall0(SYS_GETPID);
    if (tid <= 0)
        tid = tgid;
    i64 rc = syscall3(SYS_TGKILL, (i64)tgid, (i64)tid, (i64)sig);
    return (rc < 0) ? (int)(-rc) : 0;
}
int pthread_setcancelstate(int state, int *oldstate)
{
    if (state != PTHREAD_CANCEL_ENABLE && state != PTHREAD_CANCEL_DISABLE)
        return EINVAL;
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    if (oldstate)
        *oldstate = __atomic_load_n(&tcb->cancel_state_, __ATOMIC_ACQUIRE);
    __atomic_store_n(&tcb->cancel_state_, state, __ATOMIC_RELEASE);
    if (state == PTHREAD_CANCEL_ENABLE &&
        __atomic_load_n(&tcb->cancel_pending_, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&tcb->cancel_type_, __ATOMIC_ACQUIRE) == PTHREAD_CANCEL_ASYNCHRONOUS)
        pthread_exit(PTHREAD_CANCELED);
    return 0;
}
int pthread_setcanceltype(int type, int *oldtype)
{
    if (type != PTHREAD_CANCEL_DEFERRED && type != PTHREAD_CANCEL_ASYNCHRONOUS)
        return EINVAL;
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    if (oldtype)
        *oldtype = __atomic_load_n(&tcb->cancel_type_, __ATOMIC_ACQUIRE);
    __atomic_store_n(&tcb->cancel_type_, type, __ATOMIC_RELEASE);
    if (type == PTHREAD_CANCEL_ASYNCHRONOUS &&
        __atomic_load_n(&tcb->cancel_pending_, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&tcb->cancel_state_, __ATOMIC_ACQUIRE) == PTHREAD_CANCEL_ENABLE)
        pthread_exit(PTHREAD_CANCELED);
    return 0;
}
void pthread_testcancel(void)
{
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    if (__atomic_load_n(&tcb->cancel_pending_, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&tcb->cancel_state_, __ATOMIC_ACQUIRE) == PTHREAD_CANCEL_ENABLE)
        pthread_exit(PTHREAD_CANCELED);
}
#define MAX_ATFORK_HANDLERS 128
struct pthread_atfork_entry
{
    void (*prepare_)(void);
    void (*parent_)(void);
    void (*child_)(void);
};
static struct pthread_atfork_entry atfork_list__[MAX_ATFORK_HANDLERS];
static int atfork_cnt__ = 0;
static pthread_mutex_t atfork_lock__ = PTHREAD_MUTEX_INITIALIZER;
int pthread_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void))
{
    pthread_mutex_lock(&atfork_lock__);
    if (atfork_cnt__ >= MAX_ATFORK_HANDLERS)
    {
        pthread_mutex_unlock(&atfork_lock__);
        return ENOMEM;
    }
    atfork_list__[atfork_cnt__].prepare_ = prepare;
    atfork_list__[atfork_cnt__].parent_ = parent;
    atfork_list__[atfork_cnt__].child_ = child;
    atfork_cnt__++;
    pthread_mutex_unlock(&atfork_lock__);
    return 0;
}
void __pthread_atfork_prepare(void)
{
    pthread_mutex_lock(&atfork_lock__);
    for (int i = atfork_cnt__ - 1; i >= 0; i--)
    {
        if (atfork_list__[i].prepare_)
            atfork_list__[i].prepare_();
    }
    __libc_env_atfork_prepare();
    __libc_stdio_atfork_prepare();
    __libc_fd_path_atfork_prepare();
    pthread_mutex_lock(&key_lock__);
    pthread_mutex_lock(&reap_lock__);
    __libc_malloc_atfork_prepare();
}
void __pthread_atfork_parent(void)
{
    __libc_malloc_atfork_parent();
    pthread_mutex_unlock(&reap_lock__);
    pthread_mutex_unlock(&key_lock__);
    __libc_fd_path_atfork_parent();
    __libc_stdio_atfork_parent();
    __libc_env_atfork_parent();
    for (int i = 0; i < atfork_cnt__; i++)
    {
        if (atfork_list__[i].parent_)
            atfork_list__[i].parent_();
    }
    pthread_mutex_unlock(&atfork_lock__);
}
void __pthread_atfork_child(void)
{
    __libc_malloc_atfork_child();
    reap_head__ = NULL;
    reap_lock__ = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
    key_lock__ = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
    __libc_fd_path_atfork_child();
    __libc_stdio_atfork_child();
    __libc_env_atfork_child();
    __libc_cur_tcb()->tid_ = (int)syscall0(SYS_GETTID);
    atfork_lock__ = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
    for (int i = 0; i < atfork_cnt__; i++)
    {
        if (atfork_list__[i].child_)
            atfork_list__[i].child_();
    }
}
int sched_get_priority_min(int policy)
{
    if (policy == SCHED_OTHER)
        return 0;
    if (policy == SCHED_FIFO || policy == SCHED_RR)
        return 1;
    errno = EINVAL;
    return -1;
}
int sched_get_priority_max(int policy)
{
    if (policy == SCHED_OTHER)
        return 0;
    if (policy == SCHED_FIFO || policy == SCHED_RR)
        return 99;
    errno = EINVAL;
    return -1;
}
int pthread_getschedparam(pthread_t thread, int *policy, struct sched_param *param)
{
    if (!thread || !policy || !param)
        return EINVAL;
    *policy = SCHED_OTHER;
    param->sched_priority = 0;
    return 0;
}
int pthread_setschedparam(pthread_t thread, int policy, const struct sched_param *param)
{
    if (!thread || !param)
        return EINVAL;
    if (policy != SCHED_OTHER && policy != SCHED_FIFO && policy != SCHED_RR)
        return EINVAL;
    return 0;
}
void pthread_exit(void *retval)
{
    struct __triesta_tcb *tcb = __libc_cur_tcb();
    run_cleanup_handlers(tcb);
    run_tls_destructors(tcb);
    __libc_free_tls_dtv(tcb);
    tcb->retval_ = retval;
    if (!tcb->stack_map_base_)
        exit((int)(uintptr_t)retval);
    pthread_mutex_lock(&reap_lock__);
    if (__atomic_load_n(&tcb->detached_, __ATOMIC_ACQUIRE) == 1)
    {
        bool is_already = false;
        for (struct __triesta_tcb *c = reap_head__; c; c = c->reap_next_)
        {
            if (c == tcb)
            {
                is_already = true;
                break;
            }
        }
        if (!is_already)
        {
            tcb->reap_next_ = reap_head__;
            reap_head__ = tcb;
        }
    }
    pthread_mutex_unlock(&reap_lock__);
    syscall1(SYS_THREAD_EXIT, 0);
    for (;;)
        __asm__ __volatile__("pause");
}

// end