// mman.c
// last updated: 29/11/2026
#include <errno.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <triesta_types.h>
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
int madvise(void *addr, size_t length, int advice)
{
    (void)addr;
    (void)length;
    (void)advice;
    return 0;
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
    (void)addr;
    (void)length;
    (void)flags;
    syscall0(SYS_SYNC);
    return 0;
}

// end