// string.c
// last updated: 17/11/2026
#include "dlib/string.h"
void *memcpy(void *dest, const void *src, usize n)
{
    void *ret = dest;
    u8 *d = (u8 *)dest;
    const u8 *s = (const u8 *)src;
    if (n >= 8)
    {
        usize qwords = n / 8;
        n %= 8;
        __asm__ __volatile__(
            "rep movsq"
            : "+D"(d), "+S"(s), "+c"(qwords)
            :
            : "memory");
    }
    if (n > 0)
    {
        __asm__ __volatile__(
            "rep movsb"
            : "+D"(d), "+S"(s), "+c"(n)
            :
            : "memory");
    }
    return ret;
}
void *memmove(void *dest, const void *src, usize n)
{
    if (dest == src || n == 0)
        return dest;
    u8 *d = (u8 *)dest;
    const u8 *s = (const u8 *)src;
    if (d < s || d >= s + n)
        return memcpy(dest, src, n);
    d += n;
    s += n;
    while (n >= 8)
    {
        d -= 8;
        s -= 8;
        *(u64 *)d = *(const u64 *)s;
        n -= 8;
    }
    while (n > 0)
    {
        d--;
        s--;
        *d = *s;
        n--;
    }
    return dest;
}
void *memset(void *s, int c, usize n)
{
    void *ret = s;
    u8 *p = (u8 *)s;
    u8 byte = (u8)c;
    if (n >= 8)
    {
        u64 val8 = byte;
        val8 |= (val8 << 8);
        val8 |= (val8 << 16);
        val8 |= (val8 << 32);
        usize qwords = n / 8;
        n %= 8;
        __asm__ __volatile__(
            "rep stosq"
            : "+D"(p), "+c"(qwords)
            : "a"(val8)
            : "memory");
    }
    if (n > 0)
    {
        __asm__ __volatile__(
            "rep stosb"
            : "+D"(p), "+c"(n)
            : "a"((u32)byte)
            : "memory");
    }
    return ret;
}
int memcmp(const void *s1, const void *s2, usize n)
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
char *strcpy(char *dest, const char *src)
{
    char *d = dest;
    while ((*d++ = *src++) != '\0')
        ;
    return dest;
}
char *strncpy(char *dest, const char *src, usize n)
{
    char *d = dest;
    while (n > 0 && *src != '\0')
    {
        *d++ = *src++;
        n--;
    }
    while (n > 0)
    {
        *d++ = '\0';
        n--;
    }
    return dest;
}
usize strlen(const char *s)
{
    usize len = 0;
    while (s[len])
        len++;
    return len;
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
int strncmp(const char *s1, const char *s2, usize n)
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
    char *r = dest;
    while (*dest)
        dest++;
    while ((*dest++ = *src++))
        ;
    return r;
}
char *strstr(const char *haystack, const char *needle)
{
    if (!haystack || !needle)
        return 0;
    if (!*needle)
        return (char *)haystack;
    for (; *haystack; haystack++)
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
    return 0;
}

// end