// fuzz_libc.c
// last updated: 28/11/2026
#include "fuzz_common.h"
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
int fz_lc_snprintf(char *str, unsigned long size, const char *format, ...);
int fz_lc_vsnprintf(char *str, unsigned long size, const char *format, va_list args);
int fz_lc_sscanf(const char *str, const char *format, ...);
long fz_lc_strtol(const char *nptr, char **endptr, int base);
unsigned long fz_lc_strtoul(const char *nptr, char **endptr, int base);
long long fz_lc_strtoll(const char *nptr, char **endptr, int base);
unsigned long long fz_lc_strtoull(const char *nptr, char **endptr, int base);
double fz_lc_strtod(const char *nptr, char **endptr);
int fz_lc_fnmatch(const char *pattern, const char *string, int flags);
char *fz_lc_realpath(const char *path, char *resolved_path);
void fz_lc_qsort(void *base, unsigned long nmemb, unsigned long size, int (*compar)(const void *, const void *));
void *fz_lc_bsearch(const void *key, const void *base, unsigned long nmemb, unsigned long size, int (*compar)(const void *, const void *));
int fz_lc_mblen(const char *s, size_t n);
int fz_lc_mbtowc(int *pwc, const char *s, size_t n);
int fz_lc_wctomb(char *s, int wc);
static int fz_lc_errno__ = 0;
struct fz_fake_file
{
    int fd_;
    int flags_;
    int ungetc_ch_;
    int buf_pos_;
    int buf_len_;
    int last_op_;
    unsigned char buf_[4096];
};
struct fz_fake_file fz_lc_stdin_obj = {.fd_ = 0, .flags_ = 1};
struct fz_fake_file fz_lc_stdout_obj = {.fd_ = 1, .flags_ = 2};
struct fz_fake_file fz_lc_stderr_obj = {.fd_ = 2, .flags_ = 2};
int *fz_lc___errno_location(void)
{
    return &fz_lc_errno__;
}
void *fz_lc_resolve_file(void *stream)
{
    return stream;
}
size_t fz_lc_fwrite(const void *ptr, size_t size, size_t nmemb, void *stream)
{
    (void)ptr;
    (void)size;
    (void)stream;
    return nmemb;
}
char *fz_lc_fgets(char *s, int size, void *stream)
{
    (void)s;
    (void)size;
    (void)stream;
    return NULL;
}
size_t fz_lc_mbrlen(const char *s, size_t n, void *ps)
{
    (void)ps;
    if (!s || !*s || n == 0)
        return 0;
    return 1;
}
size_t fz_lc_mbrtowc(int *pwc, const char *s, size_t n, void *ps)
{
    (void)ps;
    if (!s || !*s)
        return 0;
    if (n == 0)
        return (size_t)-2;
    if (pwc)
        *pwc = (unsigned char)*s;
    return 1;
}
size_t fz_lc_wcrtomb(char *s, int wc, void *ps)
{
    (void)ps;
    if (s)
        *s = (char)wc;
    return 1;
}
size_t fz_lc_mbsrtowcs(int *dst, const char **src, size_t len, void *ps)
{
    (void)ps;
    if (!src || !*src)
        return 0;
    size_t i = 0;
    while ((*src)[i] && i < len)
    {
        if (dst)
            dst[i] = (unsigned char)(*src)[i];
        i++;
    }
    return i;
}
size_t fz_lc_wcsrtombs(char *dst, const int **src, size_t len, void *ps)
{
    (void)ps;
    if (!src || !*src)
        return 0;
    size_t i = 0;
    while ((*src)[i] && i < len)
    {
        if (dst)
            dst[i] = (char)(*src)[i];
        i++;
    }
    return i;
}
int fz_lc_getentropy(void *buf, size_t len)
{
    if (buf && len)
        memset(buf, 0x5A, len);
    return 0;
}
int fz_lc_open(const char *p, int flags, ...)
{
    (void)p;
    (void)flags;
    return -1;
}
int fz_lc_mkdir(const char *p, unsigned int mode)
{
    (void)p;
    (void)mode;
    return -1;
}
int fz_lc_stat(const char *p, void *st)
{
    if (!p || !st)
        return -1;
    memset(st, 0, 64);
    return (p[0] == '/') ? 0 : -1;
}
char *fz_lc_getcwd(char *buf, size_t sz)
{
    if (!buf || sz < 14)
        return NULL;
    memcpy(buf, "/Users/Common", 14);
    return buf;
}
int fz_lc_getpid(void)
{
    return 42;
}
static int cmp_u8(const void *a, const void *b)
{
    uint8_t x = *(const uint8_t *)a;
    uint8_t y = *(const uint8_t *)b;
    return (x > y) - (x < y);
}
static int safe_fmt_printf(char *out, size_t cap, const char *fmt, int v1, const char *s1, double d1)
{
    const char *p = fmt;
    int spec_count = 0;
    int kind = 0;
    while (*p)
    {
        if (*p == '%')
        {
            p++;
            if (*p == '%')
            {
                p++;
                continue;
            }
            if (spec_count >= 1)
                return -1;
            while (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0')
                p++;
            while (*p >= '0' && *p <= '9')
                p++;
            if (*p == '.')
            {
                p++;
                while (*p >= '0' && *p <= '9')
                    p++;
            }
            while (*p == 'l' || *p == 'h' || *p == 'z')
                p++;
            if (*p == 'd' || *p == 'i' || *p == 'u' || *p == 'x' || *p == 'X' || *p == 'o' || *p == 'c')
                kind = 1;
            else if (*p == 'f' || *p == 'F' || *p == 'e' || *p == 'g')
                kind = 2;
            else if (*p == 's')
                kind = 3;
            else if (*p == 'n' || *p == '*')
                return -1;
            else if (*p == '\0')
                break;
            spec_count++;
        }
        p++;
    }
    if (kind == 1)
        return fz_lc_snprintf(out, cap, fmt, v1);
    if (kind == 2)
        return fz_lc_snprintf(out, cap, fmt, d1);
    if (kind == 3)
        return fz_lc_snprintf(out, cap, fmt, s1);
    return fz_lc_snprintf(out, cap, fmt);
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_libc", size);
    if (size < 4)
        return 0;
    uint8_t op = data[0] % 6U;
    uint8_t flags = data[1];
    size_t mid = 2 + ((size > 3) ? (data[2] % (size - 2)) : 0);
    char a[512];
    char b[512];
    size_t alen = mid - 2;
    if (alen >= sizeof(a))
        alen = sizeof(a) - 1;
    memcpy(a, data + 2, alen);
    a[alen] = '\0';
    size_t blen = size - mid;
    if (blen >= sizeof(b))
        blen = sizeof(b) - 1;
    memcpy(b, data + mid, blen);
    b[blen] = '\0';
    if (op == 0)
    {
        char out[256];
        size_t cap = 1 + (flags % (sizeof(out) - 1));
        memset(out, 0xAA, sizeof(out));
        int ret = safe_fmt_printf(out, cap, a, (int)(int8_t)data[2], b, 3.14159);
        if (ret >= 0)
            assert(strnlen(out, cap) < cap);
    }
    else if (op == 1)
    {
        char s1[128] = {0};
        char s2[128] = {0};
        long long i1 = 0;
        unsigned long long u1 = 0;
        double d1 = 0.0;
        if ((flags & 3U) == 0)
            fz_lc_sscanf(b, "%31[^,],%lld,%llu,%lf", s1, &i1, &u1, &d1);
        else if ((flags & 3U) == 1)
            fz_lc_sscanf(b, "%63s %63s", s1, s2);
        else if ((flags & 3U) == 2)
            fz_lc_sscanf(b, "%llx %lld", &u1, &i1);
        else
            fz_lc_sscanf(b, "%63[a-zA-Z0-9_.-] %63[^]]", s1, s2);
    }
    else if (op == 2)
    {
        int base = (flags & 1U) ? 0 : (2 + (flags % 35));
        char *ep = NULL;
        (void)fz_lc_strtol(b, &ep, base);
        (void)fz_lc_strtoul(b, &ep, base);
        (void)fz_lc_strtoll(b, &ep, base);
        (void)fz_lc_strtoull(b, &ep, base);
        (void)fz_lc_strtod(b, &ep);
    }
    else if (op == 3)
    {
        int fnm_flags = (int)(flags & 0x1FU);
        (void)fz_lc_fnmatch(a, b, fnm_flags);
    }
    else if (op == 4)
    {
        char *r = fz_lc_realpath(b, NULL);
        free(r);
        char stack_res[256];
        (void)fz_lc_realpath(b, stack_res);
    }
    else
    {
        uint8_t arr[256];
        size_t n = (size - 2 < sizeof(arr)) ? (size - 2) : sizeof(arr);
        memcpy(arr, data + 2, n);
        fz_lc_qsort(arr, n, 1, cmp_u8);
        for (size_t i = 1; i < n; i++)
            assert(arr[i - 1] <= arr[i]);
        if (n > 0)
        {
            uint8_t key = data[1];
            void *found = fz_lc_bsearch(&key, arr, n, 1, cmp_u8);
            if (found)
                assert(*(const uint8_t *)found == key);
        }
    }
    return 0;
}

// end
