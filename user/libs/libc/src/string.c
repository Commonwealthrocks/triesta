// string.c
// last updated: 26/12/2026
#include <stdint.h>
#include <string.h>
#include <triesta_types.h>
#define SWAR_LO 0x0101010101010101ULL
#define SWAR_HI 0x8080808080808080ULL
static inline u64 swar_has_zero(u64 w)
{
    return (w - SWAR_LO) & ~w & SWAR_HI;
}
static inline u64 swar_splat(u8 c)
{
    return (u64)c * SWAR_LO;
}
static inline u64 load_u64_unaligned(const void *p)
{
    u64 v;
    __builtin_memcpy(&v, p, sizeof(v));
    return v;
}
static inline void store_u64_unaligned(void *p, u64 v)
{
    __builtin_memcpy(p, &v, sizeof(v));
}
extern void *malloc(unsigned long size);
void *memcpy(void *dest, const void *src, size_t n)
{
    void *d = dest;
    usize qwords = n / 8;
    usize rem = n % 8;
    __asm__ __volatile__("rep movsq\n\t"
                         "mov %[rem], %%rcx\n\t"
                         "rep movsb" : "+D"(dest), "+S"(src), "+c"(qwords) : [rem] "r"(rem) : "memory");
    return d;
}
void *memmove(void *dest, const void *src, size_t n)
{
    u8 *d = (u8 *)dest;
    const u8 *s = (const u8 *)src;
    if (d == s || n == 0)
        return dest;
    if (d < s || (usize)(d - s) >= n)
        return memcpy(dest, src, n);
    d += n;
    s += n;
    while (n >= 8)
    {
        d -= 8;
        s -= 8;
        store_u64_unaligned(d, load_u64_unaligned(s));
        n -= 8;
    }
    while (n--)
        *--d = *--s;
    return dest;
}
void *memset(void *s, int c, size_t n)
{
    void *p = s;
    u64 val8 = (u8)c;
    val8 |= val8 << 8;
    val8 |= val8 << 16;
    val8 |= val8 << 32;
    usize qwords = n / 8;
    usize rem = n % 8;
    __asm__ __volatile__("rep stosq\n\t"
                         "mov %[rem], %%rcx\n\t"
                         "rep stosb" : "+D"(p), "+c"(qwords) : "a"(val8), [rem] "r"(rem) : "memory");
    return s;
}
void *explicit_memset(void *s, int c, size_t n)
{
    volatile u8 *p = (volatile u8 *)s;
    while (n--)
        *p++ = (u8)c;
    __asm__ __volatile__("" : : "r"(s) : "memory");
    return s;
}
void explicit_bzero(void *s, size_t n)
{
    explicit_memset(s, 0, n);
}
void *memrchr(const void *s, int c, size_t n)
{
    const u8 *p = (const u8 *)s + n;
    u8 target = (u8)c;
    while (n--)
    {
        --p;
        if (*p == target)
            return (void *)p;
    }
    return NULL;
}
int memcmp(const void *s1, const void *s2, size_t n)
{
    const u8 *a = (const u8 *)s1;
    const u8 *b = (const u8 *)s2;
    while (n >= 8)
    {
        u64 wa = load_u64_unaligned(a);
        u64 wb = load_u64_unaligned(b);
        if (wa != wb)
        {
            u32 idx = (u32)(__builtin_ctzll(wa ^ wb) >> 3);
            return (int)a[idx] - (int)b[idx];
        }
        a += 8;
        b += 8;
        n -= 8;
    }
    while (n--)
    {
        if (*a != *b)
            return (int)*a - (int)*b;
        a++;
        b++;
    }
    return 0;
}
size_t strlen(const char *s)
{
    const u8 *p = (const u8 *)s;
    while (((uintptr_t)p & 7U) != 0)
    {
        if (*p == 0)
            return (size_t)(p - (const u8 *)s);
        p++;
    }
    for (;;)
    {
        u64 w = *(const u64 *)p;
        u64 z = swar_has_zero(w);
        if (z)
            return (size_t)(p - (const u8 *)s) + (size_t)(__builtin_ctzll(z) >> 3);
        p += 8;
    }
}
char *strcpy(char *dest, const char *src)
{
    char *d = dest;
    while ((*d++ = *src++) != '\0')
        ;
    return dest;
}
char *strncpy(char *dest, const char *src, size_t n)
{
    char *d = dest;
    while (n && (*src != '\0'))
    {
        *d++ = *src++;
        n--;
    }
    while (n)
    {
        *d++ = '\0';
        n--;
    }
    return dest;
}
char *stpcpy(char *dest, const char *src)
{
    while ((*dest = *src) != '\0')
    {
        dest++;
        src++;
    }
    return dest;
}
char *stpncpy(char *dest, const char *src, size_t n)
{
    while (n && (*src != '\0'))
    {
        *dest++ = *src++;
        n--;
    }
    char *end = dest;
    while (n)
    {
        *dest++ = '\0';
        n--;
    }
    return end;
}
size_t strlcpy(char *dest, const char *src, size_t size)
{
    size_t slen = strlen(src);
    if (size > 0)
    {
        size_t copy = (slen >= size) ? (size - 1) : slen;
        if (copy > 0)
            memcpy(dest, src, copy);
        dest[copy] = '\0';
    }
    return slen;
}
size_t strlcat(char *dest, const char *src, size_t size)
{
    size_t dlen = strnlen(dest, size);
    size_t slen = strlen(src);
    if (dlen == size)
        return size + slen;
    size_t avail = size - dlen - 1;
    size_t copy = (slen > avail) ? avail : slen;
    if (copy > 0)
        memcpy(dest + dlen, src, copy);
    dest[dlen + copy] = '\0';
    return dlen + slen;
}
int strcmp(const char *s1, const char *s2)
{
    const u8 *a = (const u8 *)s1;
    const u8 *b = (const u8 *)s2;
    if ((((uintptr_t)a ^ (uintptr_t)b) & 7U) == 0)
    {
        while (((uintptr_t)a & 7U) != 0)
        {
            if (*a != *b || *a == 0)
                return (int)*a - (int)*b;
            a++;
            b++;
        }
        for (;;)
        {
            u64 wa = *(const u64 *)a;
            u64 wb = *(const u64 *)b;
            u64 diff = wa ^ wb;
            u64 z = swar_has_zero(wa);
            if (diff | z)
            {
                u32 idx = 0;
                if (diff && z)
                {
                    u32 di = (u32)(__builtin_ctzll(diff) >> 3);
                    u32 zi = (u32)(__builtin_ctzll(z) >> 3);
                    idx = (di < zi) ? di : zi;
                }
                else if (diff)
                {
                    idx = (u32)(__builtin_ctzll(diff) >> 3);
                }
                else
                {
                    return 0;
                }
                return (int)a[idx] - (int)b[idx];
            }
            a += 8;
            b += 8;
        }
    }
    while (*a && (*a == *b))
    {
        a++;
        b++;
    }
    return (int)*a - (int)*b;
}
int strncmp(const char *s1, const char *s2, size_t n)
{
    const u8 *a = (const u8 *)s1;
    const u8 *b = (const u8 *)s2;
    if (n >= 8 && ((((uintptr_t)a ^ (uintptr_t)b) & 7U) == 0))
    {
        while (n > 0 && (((uintptr_t)a & 7U) != 0))
        {
            if (*a != *b || *a == 0)
                return (int)*a - (int)*b;
            a++;
            b++;
            n--;
        }
        while (n >= 8)
        {
            u64 wa = *(const u64 *)a;
            u64 wb = *(const u64 *)b;
            u64 diff = wa ^ wb;
            u64 z = swar_has_zero(wa);
            if (diff | z)
            {
                if (diff && z)
                {
                    u32 di = (u32)(__builtin_ctzll(diff) >> 3);
                    u32 zi = (u32)(__builtin_ctzll(z) >> 3);
                    u32 idx = (di < zi) ? di : zi;
                    return (int)a[idx] - (int)b[idx];
                }
                if (diff)
                {
                    u32 idx = (u32)(__builtin_ctzll(diff) >> 3);
                    return (int)a[idx] - (int)b[idx];
                }
                return 0;
            }
            a += 8;
            b += 8;
            n -= 8;
        }
    }
    while (n && *a && (*a == *b))
    {
        a++;
        b++;
        n--;
    }
    if (n == 0)
        return 0;
    return (int)*a - (int)*b;
}
char *strcat(char *dest, const char *src)
{
    char *d = dest;
    while (*d)
        d++;
    while ((*d++ = *src++) != '\0')
        ;
    return dest;
}
char *strncat(char *dest, const char *src, size_t n)
{
    char *d = dest;
    while (*d)
        d++;
    while (n && (*src != '\0'))
    {
        *d++ = *src++;
        n--;
    }
    *d = '\0';
    return dest;
}
char *strstr(const char *haystack, const char *needle)
{
    if (!*needle)
        return (char *)haystack;
    for (; *haystack; ++haystack)
    {
        if (*haystack == *needle)
        {
            const char *h = haystack;
            const char *n = needle;
            while (*h && *n && *h == *n)
            {
                h++;
                n++;
            }
            if (!*n)
                return (char *)haystack;
        }
    }
    return NULL;
}
char *strchr(const char *s, int c)
{
    const u8 *p = (const u8 *)s;
    u8 uc = (u8)c;
    while (((uintptr_t)p & 7U) != 0)
    {
        if (*p == uc)
            return (char *)p;
        if (*p == 0)
            return NULL;
        p++;
    }
    u64 mask = swar_splat(uc);
    for (;;)
    {
        u64 w = *(const u64 *)p;
        u64 z = swar_has_zero(w);
        u64 m = swar_has_zero(w ^ mask);
        if (m | z)
        {
            if (m && (!z || __builtin_ctzll(m) <= __builtin_ctzll(z)))
                return (char *)(p + (__builtin_ctzll(m) >> 3));
            return NULL;
        }
        p += 8;
    }
}
char *strrchr(const char *s, int c)
{
    const char *last = NULL;
    while (*s)
    {
        if (*s == (char)c)
            last = s;
        s++;
    }
    if ((char)c == '\0')
        return (char *)s;
    return (char *)last;
}
char *strdup(const char *s)
{
    if (!s)
        return NULL;
    usize len = strlen(s) + 1;
    char *copy = malloc((unsigned long)len);
    if (copy)
        memcpy(copy, s, len);
    return copy;
}
char *strndup(const char *s, size_t n)
{
    if (!s)
        return NULL;
    usize len = 0;
    while (len < n && s[len])
        len++;
    char *copy = malloc((unsigned long)(len + 1));
    if (copy)
    {
        memcpy(copy, s, len);
        copy[len] = '\0';
    }
    return copy;
}
char *strerror(int errnum)
{
    switch (errnum)
    {
    case 0:
        return "Success";
    case 1:
        return "Operation not permitted";
    case 2:
        return "No such file or directory";
    case 3:
        return "No such process";
    case 4:
        return "Interrupted system call";
    case 5:
        return "I/O error";
    case 6:
        return "No such device or address";
    case 7:
        return "Argument list too long";
    case 8:
        return "Exec format error";
    case 9:
        return "Bad file descriptor";
    case 10:
        return "No child processes";
    case 11:
        return "Resource temporarily unavailable";
    case 12:
        return "Out of memory";
    case 13:
        return "Permission denied";
    case 14:
        return "Bad address";
    case 16:
        return "Device or resource busy";
    case 17:
        return "File exists";
    case 18:
        return "Cross-device link";
    case 19:
        return "No such device";
    case 20:
        return "Not a directory";
    case 21:
        return "Is a directory";
    case 22:
        return "Invalid argument";
    case 23:
        return "File table overflow";
    case 24:
        return "Too many open files";
    case 25:
        return "Not a typewriter";
    case 27:
        return "File too large";
    case 28:
        return "No space left on device";
    case 29:
        return "Illegal seek";
    case 30:
        return "Read-only file system";
    case 31:
        return "Too many links";
    case 32:
        return "Broken pipe";
    case 33:
        return "Math argument out of domain";
    case 34:
        return "Result too large";
    case 36:
        return "File name too long";
    case 37:
        return "No locks available";
    case 38:
        return "Function not implemented";
    case 39:
        return "Directory not empty";
    case 40:
        return "Too many levels of symbolic links";
    case 75:
        return "Value too large for defined data type";
    case 95:
        return "Operation not supported";
    case 110:
        return "Connection timed out";
    case 111:
        return "Connection refused";
    case 115:
        return "Operation now in progress";
    default:
        return "Unknown error";
    }
}
int strerror_r(int errnum, char *buf, size_t buflen)
{
    if (!buf || buflen == 0)
        return err_inval;
    const char *msg = strerror(errnum);
    usize len = strlen(msg);
    if (len >= buflen)
    {
        memcpy(buf, msg, buflen - 1);
        buf[buflen - 1] = '\0';
        return err_range;
    }
    memcpy(buf, msg, len + 1);
    return 0;
}
static u8 to_lower_ascii(u8 c)
{
    if (c >= 'A' && c <= 'Z')
        return (u8)(c + ('a' - 'A'));
    return c;
}
int strcasecmp(const char *s1, const char *s2)
{
    while (*s1 && *s2)
    {
        u8 c1 = to_lower_ascii((u8)*s1);
        u8 c2 = to_lower_ascii((u8)*s2);
        if (c1 != c2)
            return (int)c1 - (int)c2;
        s1++;
        s2++;
    }
    return (int)to_lower_ascii((u8)*s1) - (int)to_lower_ascii((u8)*s2);
}
int strncasecmp(const char *s1, const char *s2, size_t n)
{
    while (n > 0 && *s1 && *s2)
    {
        u8 c1 = to_lower_ascii((u8)*s1);
        u8 c2 = to_lower_ascii((u8)*s2);
        if (c1 != c2)
            return (int)c1 - (int)c2;
        s1++;
        s2++;
        n--;
    }
    if (n == 0)
        return 0;
    return (int)to_lower_ascii((u8)*s1) - (int)to_lower_ascii((u8)*s2);
}
int ffs(int i)
{
    if (i == 0)
        return 0;
    u32 u = (u32)i;
    int bit = 1;
    while ((u & 1U) == 0)
    {
        u >>= 1;
        bit++;
    }
    return bit;
}
static bool has_char_in_set(char c, const char *set)
{
    while (*set)
    {
        if (*set == c)
            return true;
        set++;
    }
    return false;
}
void *memchr(const void *s, int c, size_t n)
{
    const u8 *p = (const u8 *)s;
    u8 uc = (u8)c;
    while (n > 0 && (((uintptr_t)p & 7U) != 0))
    {
        if (*p == uc)
            return (void *)p;
        p++;
        n--;
    }
    if (n >= 8)
    {
        u64 mask = swar_splat(uc);
        while (n >= 8)
        {
            u64 w = *(const u64 *)p;
            u64 m = swar_has_zero(w ^ mask);
            if (m)
                return (void *)(p + (__builtin_ctzll(m) >> 3));
            p += 8;
            n -= 8;
        }
    }
    while (n--)
    {
        if (*p == uc)
            return (void *)p;
        p++;
    }
    return NULL;
}
int strcoll(const char *s1, const char *s2)
{
    return strcmp(s1, s2);
}
size_t strxfrm(char *dest, const char *src, size_t n)
{
    usize len = strlen(src);
    if (n > 0 && dest)
    {
        usize copy = (len < n) ? len : (n - 1);
        memcpy(dest, src, copy);
        dest[copy] = '\0';
    }
    return (size_t)len;
}
size_t strspn(const char *s, const char *accept)
{
    const char *p = s;
    while (*p && has_char_in_set(*p, accept))
        p++;
    return (size_t)(p - s);
}
size_t strcspn(const char *s, const char *reject)
{
    const char *p = s;
    while (*p && !has_char_in_set(*p, reject))
        p++;
    return (size_t)(p - s);
}
char *strpbrk(const char *s, const char *accept)
{
    while (*s)
    {
        if (has_char_in_set(*s, accept))
            return (char *)s;
        s++;
    }
    return NULL;
}
char *strtok_r(char *str, const char *delim, char **saveptr)
{
    char *s = str ? str : (saveptr ? *saveptr : NULL);
    if (!s)
        return NULL;
    s += strspn(s, delim);
    if (*s == '\0')
    {
        if (saveptr)
            *saveptr = NULL;
        return NULL;
    }
    char *tok = s;
    s += strcspn(s, delim);
    if (*s != '\0')
    {
        *s = '\0';
        s++;
    }
    else
        s = NULL;
    if (saveptr)
        *saveptr = s;
    return tok;
}
char *strtok(char *str, const char *delim)
{
    static char *save__ = NULL;
    return strtok_r(str, delim, &save__);
}
size_t strnlen(const char *s, size_t maxlen)
{
    const u8 *p = (const u8 *)s;
    size_t rem = maxlen;
    while (rem > 0 && (((uintptr_t)p & 7U) != 0))
    {
        if (*p == 0)
            return (size_t)(p - (const u8 *)s);
        p++;
        rem--;
    }
    while (rem >= 8)
    {
        u64 w = *(const u64 *)p;
        u64 z = swar_has_zero(w);
        if (z)
            return (size_t)(p - (const u8 *)s) + (size_t)(__builtin_ctzll(z) >> 3);
        p += 8;
        rem -= 8;
    }
    while (rem > 0 && *p)
    {
        p++;
        rem--;
    }
    return (size_t)(p - (const u8 *)s);
}

// end