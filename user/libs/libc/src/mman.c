// mman.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
extern i64 __syscall_ret(i64 ret);
void *mmap(void *addr, u64 length, int prot, int flags, int fd, i64 offset)
{
    struct sys_mmap_args args;
    args.addr = addr;
    args.length = length;
    args.prot = prot;
    args.flags = flags;
    args.fd = fd;
    args.offset = offset;
    i64 ret = syscall1(SYS_MMAP, (i64)&args);
    if (ret < 0 && ret >= -4095)
    {
        errno = (int)(-ret);
        return MAP_FAILED;
    }
    return (void *)ret;
}
int munmap(void *addr, u64 length)
{
    return (int)__syscall_ret(syscall2(SYS_MUNMAP, (i64)addr, (i64)length));
}
int mprotect(void *addr, u64 length, int prot)
{
    return (int)__syscall_ret(syscall3(SYS_MPROTECT, (i64)addr, (i64)length, (i64)prot));
}
void *mremap(void *old_address, size_t old_size, size_t new_size, int flags, ...)
{
    void *new_address = 0;
    if (flags & MREMAP_FIXED)
    {
        va_list ap;
        va_start(ap, flags);
        new_address = va_arg(ap, void *);
        va_end(ap);
    }
    struct sys_mremap_args args;
    args.old_addr_ = old_address;
    args.old_size_ = (unsigned long long)old_size;
    args.new_size_ = (unsigned long long)new_size;
    args.flags_ = flags;
    args.pad_ = 0;
    args.new_addr_ = new_address;
    i64 ret = syscall1(SYS_MREMAP, (i64)&args);
    if (ret < 0 && ret >= -4095)
    {
        errno = (int)(-ret);
        return MAP_FAILED;
    }
    return (void *)ret;
}
int madvise(void *addr, size_t length, int advice)
{
    return (int)__syscall_ret(syscall3(SYS_MADVISE, (i64)addr, (i64)length, (i64)advice));
}
int mlock(const void *addr, size_t len)
{
    (void)addr;
    (void)len;
    return 0;
}
int munlock(const void *addr, size_t len)
{
    (void)addr;
    (void)len;
    return 0;
}
int mlockall(int flags)
{
    (void)flags;
    return 0;
}
int munlockall(void)
{
    return 0;
}
int msync(void *addr, size_t length, int flags)
{
    return (int)__syscall_ret(syscall3(SYS_MSYNC, (i64)addr, (i64)length, (i64)flags));
}
static int build_shm_path(const char *name, char *out_buf, usize cap)
{
    if (!name || !out_buf || cap < 12)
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
    int w = snprintf(out_buf, cap, "/dev/shm/%s", p);
    if (w < 0 || (usize)w >= cap)
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}
int shm_open(const char *name, int oflag, mode_t mode)
{
    char path[256];
    if (build_shm_path(name, path, sizeof(path)) < 0)
        return -1;
    return open(path, oflag | O_CLOEXEC | O_NOFOLLOW, mode);
}
int shm_unlink(const char *name)
{
    char path[256];
    if (build_shm_path(name, path, sizeof(path)) < 0)
        return -1;
    return unlink(path);
}

// end