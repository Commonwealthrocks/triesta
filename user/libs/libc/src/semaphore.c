// semaphore.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
#define SEM_FUTEX_ARG2(op, val) (((i64)(i32)(val) << 32) | (i64)(u32)(op))
#define SEM_OPEN_MAX 256
#define SEM_PAGE_SIZE 4096U
struct named_sem_slot
{
    bool is_used_;
    u64 dev_;
    u64 ino_;
    sem_t *ptr_;
    u32 refs_;
};
static struct named_sem_slot sem_slots__[SEM_OPEN_MAX];
static pthread_mutex_t sem_tbl_lock__ = PTHREAD_MUTEX_INITIALIZER;
static u32 sem_tmp_seq__ = 0;
static int build_sem_path(const char *name, char *out_buf, usize cap)
{
    if (!name || !out_buf || cap < 16)
    {
        errno = EINVAL;
        return -1;
    }
    const char *p = name;
    while (*p == '/')
        p++;
    if (*p == '\0' || strcmp(p, ".") == 0 || strcmp(p, "..") == 0 || strchr(p, '/') != NULL)
    {
        errno = EINVAL;
        return -1;
    }
    int w = snprintf(out_buf, cap, "/dev/shm/sem.%s", p);
    if (w < 0 || (usize)w >= cap)
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}
static int publish_new_sem(const char *path, mode_t mode, unsigned int value)
{
    u8 page[SEM_PAGE_SIZE];
    memset(page, 0, sizeof(page));
    sem_t *init_sem = (sem_t *)(void *)page;
    init_sem->count_ = (int)value;
    init_sem->waiters_ = 0;
    u32 seq = __atomic_add_fetch(&sem_tmp_seq__, 1U, __ATOMIC_RELAXED);
    char tmp_path[256];
    snprintf(tmp_path, sizeof(tmp_path), "/dev/shm/.sem.%d.%u", getpid(), seq);
    int tfd = open(tmp_path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (tfd < 0)
        return -1;
    usize off = 0;
    while (off < sizeof(page))
    {
        ssize_t n = write(tfd, page + off, sizeof(page) - off);
        if (n <= 0)
        {
            int saved = (n < 0) ? errno : EIO;
            close(tfd);
            unlink(tmp_path);
            errno = saved;
            return -1;
        }
        off += (usize)n;
    }
    fchmod(tfd, mode & 0777U);
    close(tfd);
    int lrc = link(tmp_path, path);
    int lerr = errno;
    unlink(tmp_path);
    if (lrc < 0)
    {
        errno = lerr;
        return -1;
    }
    return 0;
}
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
sem_t *sem_open(const char *name, int oflag, ...)
{
    char path[256];
    if (build_sem_path(name, path, sizeof(path)) < 0)
        return SEM_FAILED;
    mode_t mode = 0644;
    unsigned int value = 0;
    if (oflag & O_CREAT)
    {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, unsigned int);
        value = va_arg(ap, unsigned int);
        va_end(ap);
        if (value > (unsigned int)SEM_VALUE_MAX)
        {
            errno = EINVAL;
            return SEM_FAILED;
        }
        if (publish_new_sem(path, mode, value) < 0)
        {
            if (errno != EEXIST || (oflag & O_EXCL))
                return SEM_FAILED;
        }
    }
    int fd = open(path, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return SEM_FAILED;
    struct stat st;
    if (fstat(fd, &st) < 0)
    {
        int saved = errno;
        close(fd);
        errno = saved;
        return SEM_FAILED;
    }
    if (st.st_size < (off_t)sizeof(sem_t))
    {
        close(fd);
        errno = EINVAL;
        return SEM_FAILED;
    }
    pthread_mutex_lock(&sem_tbl_lock__);
    int free_idx = -1;
    for (int i = 0; i < SEM_OPEN_MAX; i++)
    {
        if (sem_slots__[i].is_used_)
        {
            if (sem_slots__[i].dev_ == (u64)st.st_dev && sem_slots__[i].ino_ == (u64)st.st_ino)
            {
                sem_slots__[i].refs_++;
                sem_t *existing = sem_slots__[i].ptr_;
                pthread_mutex_unlock(&sem_tbl_lock__);
                close(fd);
                return existing;
            }
        }
        else if (free_idx < 0)
        {
            free_idx = i;
        }
    }
    if (free_idx < 0)
    {
        pthread_mutex_unlock(&sem_tbl_lock__);
        close(fd);
        errno = EMFILE;
        return SEM_FAILED;
    }
    void *mapped = mmap(NULL, SEM_PAGE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    int merr = errno;
    close(fd);
    if (mapped == MAP_FAILED)
    {
        pthread_mutex_unlock(&sem_tbl_lock__);
        errno = merr;
        return SEM_FAILED;
    }
    sem_slots__[free_idx].is_used_ = true;
    sem_slots__[free_idx].dev_ = (u64)st.st_dev;
    sem_slots__[free_idx].ino_ = (u64)st.st_ino;
    sem_slots__[free_idx].ptr_ = (sem_t *)mapped;
    sem_slots__[free_idx].refs_ = 1U;
    pthread_mutex_unlock(&sem_tbl_lock__);
    return (sem_t *)mapped;
}
int sem_close(sem_t *sem)
{
    if (!sem)
    {
        errno = EINVAL;
        return -1;
    }
    pthread_mutex_lock(&sem_tbl_lock__);
    for (int i = 0; i < SEM_OPEN_MAX; i++)
    {
        if (sem_slots__[i].is_used_ && sem_slots__[i].ptr_ == sem)
        {
            if (sem_slots__[i].refs_ > 1U)
            {
                sem_slots__[i].refs_--;
                pthread_mutex_unlock(&sem_tbl_lock__);
                return 0;
            }
            sem_slots__[i].is_used_ = false;
            sem_slots__[i].ptr_ = NULL;
            sem_slots__[i].refs_ = 0;
            pthread_mutex_unlock(&sem_tbl_lock__);
            return munmap(sem, SEM_PAGE_SIZE);
        }
    }
    pthread_mutex_unlock(&sem_tbl_lock__);
    errno = EINVAL;
    return -1;
}
int sem_unlink(const char *name)
{
    char path[256];
    if (build_sem_path(name, path, sizeof(path)) < 0)
        return -1;
    return unlink(path);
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
        i64 frc = 0;
        cur = __atomic_load_n(&sem->count_, __ATOMIC_ACQUIRE);
        if (cur == 0)
            frc = syscall3(SYS_FUTEX, (i64)(uintptr_t)&sem->count_, SEM_FUTEX_ARG2(FUTEX_WAIT, 0), 0);
        __atomic_sub_fetch(&sem->waiters_, 1, __ATOMIC_RELEASE);
        if (frc == -EINTR)
        {
            errno = EINTR;
            return -1;
        }
    }
}
int sem_clockwait(sem_t *sem, clockid_t clockid, const struct timespec *abs_timeout)
{
    if (!sem)
    {
        errno = EINVAL;
        return -1;
    }
    if (sem_trywait(sem) == 0)
        return 0;
    if (!abs_timeout || abs_timeout->tv_nsec < 0 || abs_timeout->tv_nsec >= 1000000000LL)
    {
        errno = EINVAL;
        return -1;
    }
    if (clockid != CLOCK_REALTIME && clockid != CLOCK_MONOTONIC)
    {
        errno = EINVAL;
        return -1;
    }
    for (;;)
    {
        if (sem_trywait(sem) == 0)
            return 0;
        struct timespec now;
        if (clock_gettime(clockid, &now) < 0)
            return -1;
        i64 dsec = (i64)abs_timeout->tv_sec - (i64)now.tv_sec;
        i64 dnsec = (i64)abs_timeout->tv_nsec - (i64)now.tv_nsec;
        if (dnsec < 0)
        {
            dsec--;
            dnsec += 1000000000LL;
        }
        if (dsec < 0 || (dsec == 0 && dnsec <= 0))
        {
            errno = ETIMEDOUT;
            return -1;
        }
        u64 rem_ns = (dsec > 9000000000LL) ? 9000000000000000000ULL : ((u64)dsec * 1000000000ULL + (u64)dnsec);
        __atomic_add_fetch(&sem->waiters_, 1, __ATOMIC_ACQ_REL);
        i64 frc = 0;
        int cur = __atomic_load_n(&sem->count_, __ATOMIC_ACQUIRE);
        if (cur == 0)
            frc = syscall3(SYS_FUTEX, (i64)(uintptr_t)&sem->count_, SEM_FUTEX_ARG2(FUTEX_WAIT, 0), (i64)rem_ns);
        __atomic_sub_fetch(&sem->waiters_, 1, __ATOMIC_RELEASE);
        if (frc == -EINTR)
        {
            errno = EINTR;
            return -1;
        }
        if (frc == -ETIMEDOUT)
        {
            if (sem_trywait(sem) == 0)
                return 0;
            errno = ETIMEDOUT;
            return -1;
        }
    }
}
int sem_timedwait(sem_t *sem, const struct timespec *abs_timeout)
{
    return sem_clockwait(sem, CLOCK_REALTIME, abs_timeout);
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