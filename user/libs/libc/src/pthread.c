// pthread.c
// last updated: 17/11/2026
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <triesta_types.h>
#define MAX_PTHREAD_KEYS 64
struct pthread_key_slot
{
    bool is_in_use_;
    void (*destructor_)(void *);
    void *value_;
};
static struct pthread_key_slot keys__[MAX_PTHREAD_KEYS];
static pthread_mutex_t key_lock__ = PTHREAD_MUTEX_INITIALIZER;
pthread_t pthread_self(void)
{
    return (pthread_t)1;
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
        return 0;
    }
    while (__atomic_load_n(once_control, __ATOMIC_ACQUIRE) != 2)
        sched_yield();
    return 0;
}
int pthread_mutexattr_init(pthread_mutexattr_t *attr)
{
    if (!attr)
        return EINVAL;
    attr->type = PTHREAD_MUTEX_DEFAULT;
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
    (void)mutex;
    return 0;
}
int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    if (!mutex)
        return EINVAL;
    pthread_t self = pthread_self();
    if (mutex->type == PTHREAD_MUTEX_RECURSIVE && mutex->locked && mutex->owner == self)
    {
        mutex->recursive_depth++;
        return 0;
    }
    while (__atomic_exchange_n(&mutex->locked, 1, __ATOMIC_ACQUIRE) != 0)
        sched_yield();
    mutex->owner = self;
    mutex->recursive_depth = 1;
    return 0;
}
int pthread_mutex_trylock(pthread_mutex_t *mutex)
{
    if (!mutex)
        return EINVAL;
    pthread_t self = pthread_self();
    if (mutex->type == PTHREAD_MUTEX_RECURSIVE && mutex->locked && mutex->owner == self)
    {
        mutex->recursive_depth++;
        return 0;
    }
    if (__atomic_exchange_n(&mutex->locked, 1, __ATOMIC_ACQUIRE) == 0)
    {
        mutex->owner = self;
        mutex->recursive_depth = 1;
        return 0;
    }
    return EBUSY;
}
int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    if (!mutex)
        return EINVAL;
    if (mutex->type == PTHREAD_MUTEX_RECURSIVE && mutex->recursive_depth > 1)
    {
        mutex->recursive_depth--;
        return 0;
    }
    mutex->recursive_depth = 0;
    mutex->owner = 0;
    __atomic_store_n(&mutex->locked, 0, __ATOMIC_RELEASE);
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
    (void)attr;
    if (!cond)
        return EINVAL;
    cond->seq = 0;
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
    int old = __atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE);
    pthread_mutex_unlock(mutex);
    while (__atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE) == old)
        sched_yield();
    pthread_mutex_lock(mutex);
    return 0;
}
int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *abstime)
{
    if (!cond || !mutex || !abstime)
        return EINVAL;
    if (abstime->tv_nsec < 0 || abstime->tv_nsec >= 1000000000L)
        return EINVAL;
    int old = __atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE);
    pthread_mutex_unlock(mutex);
    int rc = 0;
    while (__atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE) == old)
    {
        struct timespec now;
        if (clock_gettime(CLOCK_REALTIME, &now) == 0)
        {
            if (now.tv_sec > abstime->tv_sec || (now.tv_sec == abstime->tv_sec && now.tv_nsec >= abstime->tv_nsec))
            {
                rc = ETIMEDOUT;
                break;
            }
        }
        sched_yield();
    }
    pthread_mutex_lock(mutex);
    return rc;
}
int pthread_cond_signal(pthread_cond_t *cond)
{
    if (!cond)
        return EINVAL;
    __atomic_add_fetch(&cond->seq, 1, __ATOMIC_RELEASE);
    return 0;
}
int pthread_cond_broadcast(pthread_cond_t *cond)
{
    return pthread_cond_signal(cond);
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
        while (__atomic_load_n(&rwlock->writer, __ATOMIC_ACQUIRE) != 0)
            sched_yield();
        __atomic_add_fetch(&rwlock->readers, 1, __ATOMIC_ACQ_REL);
        if (__atomic_load_n(&rwlock->writer, __ATOMIC_ACQUIRE) == 0)
            return 0;
        __atomic_sub_fetch(&rwlock->readers, 1, __ATOMIC_RELEASE);
    }
}
int pthread_rwlock_wrlock(pthread_rwlock_t *rwlock)
{
    if (!rwlock)
        return EINVAL;
    while (__atomic_exchange_n(&rwlock->writer, 1, __ATOMIC_ACQUIRE) != 0)
        sched_yield();
    while (__atomic_load_n(&rwlock->readers, __ATOMIC_ACQUIRE) != 0)
        sched_yield();
    return 0;
}
int pthread_rwlock_unlock(pthread_rwlock_t *rwlock)
{
    if (!rwlock)
        return EINVAL;
    if (__atomic_load_n(&rwlock->writer, __ATOMIC_ACQUIRE))
        __atomic_store_n(&rwlock->writer, 0, __ATOMIC_RELEASE);
    else
        __atomic_sub_fetch(&rwlock->readers, 1, __ATOMIC_RELEASE);
    return 0;
}
int pthread_key_create(pthread_key_t *key, void (*destructor)(void *))
{
    if (!key)
        return EINVAL;
    pthread_mutex_lock(&key_lock__);
    for (pthread_key_t i = 0; i < MAX_PTHREAD_KEYS; i++)
    {
        if (!keys__[i].is_in_use_)
        {
            keys__[i].is_in_use_ = true;
            keys__[i].destructor_ = destructor;
            keys__[i].value_ = NULL;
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
    if (key >= MAX_PTHREAD_KEYS)
        return EINVAL;
    pthread_mutex_lock(&key_lock__);
    keys__[key].is_in_use_ = false;
    keys__[key].destructor_ = NULL;
    keys__[key].value_ = NULL;
    pthread_mutex_unlock(&key_lock__);
    return 0;
}
void *pthread_getspecific(pthread_key_t key)
{
    if (key >= MAX_PTHREAD_KEYS || !keys__[key].is_in_use_)
        return NULL;
    return keys__[key].value_;
}
int pthread_setspecific(pthread_key_t key, const void *value)
{
    if (key >= MAX_PTHREAD_KEYS || !keys__[key].is_in_use_)
        return EINVAL;
    keys__[key].value_ = (void *)value;
    return 0;
}
int pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start_routine)(void *), void *arg)
{
    (void)thread;
    (void)attr;
    (void)start_routine;
    (void)arg;
    return ENOSYS;
}
int pthread_join(pthread_t thread, void **retval)
{
    (void)thread;
    (void)retval;
    return ENOSYS;
}
int pthread_detach(pthread_t thread)
{
    (void)thread;
    return ENOSYS;
}
void pthread_exit(void *retval)
{
    (void)retval;
    exit(0);
}

// end