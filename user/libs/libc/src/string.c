// string.c
// last updated: 17/11/2026
#include <string.h>
#include <triesta_types.h>
extern void *malloc(unsigned long size);
void *memcpy(void *dest, const void *src, size_t n)
{
    void *d = dest;
    usize qwords = n / 8;
    usize rem = n % 8;
    __asm__ __volatile__( "rep movsq\n\t" "mov %[rem], %%rcx\n\t" "rep movsb" : "+D"(dest), "+S"(src), "+c"(qwords) : [rem] "r"(rem) : "memory" );
    return d;
}
void *memmove(void *dest, const void *src, size_t n)
{
    char *d = (char *)dest;
    const char *s = (const char *)src;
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
    __asm__ __volatile__( "rep stosq\n\t" "mov %[rem], %%rcx\n\t" "rep stosb" : "+D"(p), "+c"(qwords) : "a"(val8), [rem] "r"(rem) : "memory" );
    return s;
}
void explicit_bzero(void *s, size_t n)
{
    volatile u8 *p = (volatile u8 *)s;
    while (n--)
        *p++ = 0;
    __asm__ __volatile__("" : : "r"(s) : "memory");
}
int memcmp(const void *s1, const void *s2, size_t n)
{
    const u8 *a = (const u8 *)s1;
    const u8 *b = (const u8 *)s2;
    while (n--)
    {
        if (*a != *b)
            return *a - *b;
        a++;
        b++;
    }
    return 0;
}
size_t strlen(const char *s)
{
    usize len = 0;
    while (s[len])
        len++;
    return (size_t)len;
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
int strcmp(const char *s1, const char *s2)
{
    while (*s1 && (*s1 == *s2))
    {
        s1++;
        s2++;
    }
    return *(const u8 *)s1 - *(const u8 *)s2;
}
int strncmp(const char *s1, const char *s2, size_t n)
{
    while (n && *s1 && (*s1 == *s2))
    {
        s1++;
        s2++;
        n--;
    }
    if (n == 0)
        return 0;
    return *(const u8 *)s1 - *(const u8 *)s2;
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
    while (*s)
    {
        if (*s == (char)c)
            return (char *)s;
        s++;
    }
    if ((char)c == '\0')
        return (char *)s;
    return NULL;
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

// end