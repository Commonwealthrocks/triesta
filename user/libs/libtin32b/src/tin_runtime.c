// tin_runtime.c
// last updated: 20/11/2026
#include <sys/mman.h>
#include <sys/syscall.h>
#include <triesta/raw.h>
#include <triesta/sandbox.h>
tin_status tin_sandbox_apply(u32 profile)
{
    return (tin_status)tin_raw_call1(SYS_TIN_SANDBOX_APPLY, (i64)profile);
}
tin_status tin_rand_fill(void *buf, usize len)
{
    if (len > 0 && !buf)
        return -err_fault;
    return (tin_status)tin_raw_call2(SYS_TIN_RAND_FILL, (i64)buf, (i64)len);
}
__attribute__((weak)) void *mmap(void *addr, unsigned long long length, int prot, int flags, int fd, long long offset)
{
    struct sys_mmap_args args;
    args.addr = addr;
    args.length = length;
    args.prot = prot;
    args.flags = flags;
    args.fd = fd;
    args.offset = offset;
    i64 rc = tin_raw_call1(SYS_MMAP, (i64)&args);
    if (rc < 0)
        return MAP_FAILED;
    return (void *)(usize)rc;
}
__attribute__((weak)) int munmap(void *addr, unsigned long long length)
{
    i64 rc = tin_raw_call2(SYS_MUNMAP, (i64)addr, (i64)length);
    return (rc < 0) ? -1 : 0;
}
__attribute__((weak)) int mprotect(void *addr, unsigned long long length, int prot)
{
    i64 rc = tin_raw_call3(SYS_MPROTECT, (i64)addr, (i64)length, (i64)prot);
    return (rc < 0) ? -1 : 0;
}
__attribute__((weak)) void *memcpy(void *dst, const void *src, usize n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--)
        *d++ = *s++;
    return dst;
}
__attribute__((weak)) void *memmove(void *dst, const void *src, usize n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d < s)
    {
        while (n--)
            *d++ = *s++;
    }
    else if (d > s)
    {
        d += n;
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}
__attribute__((weak)) void *memset(void *dst, int c, usize n)
{
    u8 *d = (u8 *)dst;
    while (n--)
        *d++ = (u8)c;
    return dst;
}
__attribute__((weak)) int memcmp(const void *a, const void *b, usize n)
{
    const u8 *pa = (const u8 *)a;
    const u8 *pb = (const u8 *)b;
    while (n--)
    {
        if (*pa != *pb)
            return (int)*pa - (int)*pb;
        pa++;
        pb++;
    }
    return 0;
}
__attribute__((weak)) usize strlen(const char *s)
{
    usize n = 0;
    while (s && s[n])
        n++;
    return n;
}
__attribute__((weak)) int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
    {
        a++;
        b++;
    }
    return (int)(u8)*a - (int)(u8)*b;
}
__attribute__((weak)) int strncmp(const char *a, const char *b, usize n)
{
    while (n--)
    {
        if (*a != *b)
            return (int)(u8)*a - (int)(u8)*b;
        if (*a == '\0')
            return 0;
        a++;
        b++;
    }
    return 0;
}
__attribute__((weak)) char *strcpy(char *dst, const char *src)
{
    char *r = dst;
    while ((*dst++ = *src++) != '\0')
    {
    }
    return r;
}
__attribute__((weak)) char *strncpy(char *dst, const char *src, usize n)
{
    usize i = 0;
    for (; i < n && src[i]; i++)
        dst[i] = src[i];
    for (; i < n; i++)
        dst[i] = '\0';
    return dst;
}
__attribute__((weak)) char *strchr(const char *s, int c)
{
    char ch = (char)c;
    while (*s)
    {
        if (*s == ch)
            return (char *)s;
        s++;
    }
    return ch == '\0' ? (char *)s : (char *)0;
}
struct tin_alloc_hdr
{
    usize map_len_;
    usize magic_;
};
__attribute__((weak)) void *malloc(usize size)
{
    if (size == 0)
        size = 1;
    usize need = (size + sizeof(struct tin_alloc_hdr) + 4095ULL) & ~4095ULL;
    void *m = mmap((void *)0, need, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (m == MAP_FAILED)
        return (void *)0;
    struct tin_alloc_hdr *h = (struct tin_alloc_hdr *)m;
    h->map_len_ = need;
    h->magic_ = 0x54494E4D414C4C4FULL;
    return (void *)(h + 1);
}
__attribute__((weak)) void free(void *ptr)
{
    if (!ptr)
        return;
    struct tin_alloc_hdr *h = ((struct tin_alloc_hdr *)ptr) - 1;
    if (h->magic_ == 0x54494E4D414C4C4FULL && h->map_len_ > 0)
    {
        h->magic_ = 0;
        munmap(h, h->map_len_);
    }
}

// end