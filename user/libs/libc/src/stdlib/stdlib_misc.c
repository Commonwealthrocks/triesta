// stdlib_misc.c
// last updated: 27/12/2026
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include <wchar.h>
static u64 mk_temp_seed(const char *tmpl)
{
    static u64 mktemp_seq__ = 1;
    u64 entropy = 0;
    if (getentropy(&entropy, sizeof(entropy)) != 0)
        entropy = (u64)(uintptr_t)&entropy;
    return entropy ^ ((u64)(uintptr_t)tmpl) ^ ((u64)getpid() << 16) ^ (mktemp_seq__++ * 0x9E3779B97F4A7C15ULL);
}
static void fill_temp_suffix(char *out_suffix, u64 rng, int attempt)
{
    static const char charset__[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    u64 v = rng ^ (u64)(attempt * 0xBF58476D1CE4E5B9ULL);
    for (int i = 0; i < 6; i++)
    {
        v ^= v << 13;
        v ^= v >> 7;
        v ^= v << 17;
        out_suffix[i] = charset__[v % 62];
    }
}
int mkstemp(char *tmpl)
{
    if (!tmpl)
    {
        errno = EINVAL;
        return -1;
    }
    usize len = strlen(tmpl);
    if (len < 6 || strcmp(tmpl + len - 6, "XXXXXX") != 0)
    {
        errno = EINVAL;
        return -1;
    }
    u64 rng = mk_temp_seed(tmpl);
    for (int attempt = 0; attempt < 256; attempt++)
    {
        fill_temp_suffix(tmpl + len - 6, rng, attempt);
        int fd = open(tmpl, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0)
            return fd;
        if (errno != EEXIST)
            return -1;
    }
    memcpy(tmpl + len - 6, "XXXXXX", 6);
    errno = EEXIST;
    return -1;
}
char *mkdtemp(char *tmpl)
{
    if (!tmpl)
    {
        errno = EINVAL;
        return 0;
    }
    usize len = strlen(tmpl);
    if (len < 6 || strcmp(tmpl + len - 6, "XXXXXX") != 0)
    {
        errno = EINVAL;
        return 0;
    }
    u64 rng = mk_temp_seed(tmpl);
    for (int attempt = 0; attempt < 256; attempt++)
    {
        fill_temp_suffix(tmpl + len - 6, rng, attempt);
        if (mkdir(tmpl, 0700) == 0)
            return tmpl;
        if (errno != EEXIST)
            return 0;
    }
    memcpy(tmpl + len - 6, "XXXXXX", 6);
    errno = EEXIST;
    return 0;
}
char *mktemp(char *tmpl)
{
    if (!tmpl)
    {
        errno = EINVAL;
        return 0;
    }
    usize len = strlen(tmpl);
    if (len < 6 || strcmp(tmpl + len - 6, "XXXXXX") != 0)
    {
        errno = EINVAL;
        tmpl[0] = '\0';
        return tmpl;
    }
    u64 rng = mk_temp_seed(tmpl);
    struct stat st;
    for (int attempt = 0; attempt < 256; attempt++)
    {
        fill_temp_suffix(tmpl + len - 6, rng, attempt);
        if (stat(tmpl, &st) != 0)
            return tmpl;
    }
    tmpl[0] = '\0';
    errno = EEXIST;
    return tmpl;
}
static bool parse_drive_pfx_libc(const char *s, int *out_len, char *out_id, int id_cap)
{
    if (!s || !s[0])
        return false;
    if (((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z')) && s[1] == ':')
    {
        if (out_len)
            *out_len = 2;
        if (out_id && id_cap >= 2)
        {
            char c = s[0];
            if (c >= 'A' && c <= 'Z')
                c = (char)(c + 32);
            out_id[0] = c;
            out_id[1] = '\0';
        }
        return true;
    }
    if (s[0] == '_')
    {
        int i = 1;
        while (s[i] >= '0' && s[i] <= '9' && i < 10)
            i++;
        if (i > 1 && ((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z')) && s[i + 1] == ':')
        {
            if (out_len)
                *out_len = i + 2;
            if (out_id && id_cap > i + 1)
            {
                for (int k = 0; k < i; k++)
                    out_id[k] = s[k];
                char c = s[i];
                if (c >= 'A' && c <= 'Z')
                    c = (char)(c + 32);
                out_id[i] = c;
                out_id[i + 1] = '\0';
            }
            return true;
        }
    }
    return false;
}
char *realpath(const char *path, char *resolved_path)
{
    if (!path)
    {
        errno = EINVAL;
        return 0;
    }
    if (path[0] == '\0')
    {
        errno = ENOENT;
        return 0;
    }
    char work[4096];
    usize wpos = 0;
    const char *p = path;
    int dpfx_len = 0;
    char drv_id[16] = {0};
    bool has_drv = parse_drive_pfx_libc(p, &dpfx_len, drv_id, sizeof(drv_id));
    if (!has_drv && (p[0] == '/' || p[0] == '\\'))
    {
        int sub_len = 0;
        if (parse_drive_pfx_libc(p + 1, &sub_len, drv_id, sizeof(drv_id)) &&
            (p[1 + sub_len] == '\0' || p[1 + sub_len] == '/' || p[1 + sub_len] == '\\'))
        {
            p++;
            dpfx_len = sub_len;
            has_drv = true;
        }
    }
    if (has_drv)
    {
        p += dpfx_len;
        if (drv_id[0] == 'c' && drv_id[1] == '\0')
        {
            work[wpos++] = '/';
        }
        else
        {
            const char *base = "/System/Drives/";
            for (int k = 0; base[k] && wpos + 2 < sizeof(work); k++)
                work[wpos++] = base[k];
            for (int k = 0; drv_id[k] && wpos + 2 < sizeof(work); k++)
                work[wpos++] = drv_id[k];
            work[wpos++] = '/';
        }
        while (*p == '/' || *p == '\\')
            p++;
    }
    else if (p[0] == '\\')
    {
        char cwd[4096];
        if (getcwd(cwd, sizeof(cwd)) && strncmp(cwd, "/System/Drives/", 15) == 0)
        {
            const char *d = cwd + 15;
            usize dlen = 0;
            while (d[dlen] && d[dlen] != '/' && dlen < 15)
                dlen++;
            if (dlen > 0 && wpos + 16 + dlen < sizeof(work))
            {
                memcpy(work + wpos, "/System/Drives/", 15);
                wpos += 15;
                memcpy(work + wpos, d, dlen);
                wpos += dlen;
                work[wpos++] = '/';
            }
        }
        if (wpos == 0)
            work[wpos++] = '/';
        while (*p == '\\' || *p == '/')
            p++;
    }
    else if (p[0] != '/')
    {
        char cwd[4096];
        if (!getcwd(cwd, sizeof(cwd)))
            return 0;
        const char *c = cwd;
        int cpfx = 0;
        char cid[16] = {0};
        if (parse_drive_pfx_libc(c, &cpfx, cid, sizeof(cid)))
        {
            c += cpfx;
            if (!(cid[0] == 'c' && cid[1] == '\0'))
            {
                const char *base = "/System/Drives/";
                for (int k = 0; base[k] && wpos + 2 < sizeof(work); k++)
                    work[wpos++] = base[k];
                for (int k = 0; cid[k] && wpos + 2 < sizeof(work); k++)
                    work[wpos++] = cid[k];
            }
        }
        while (*c && wpos + 2 < sizeof(work))
        {
            work[wpos++] = (*c == '\\') ? '/' : *c;
            c++;
        }
        if (wpos == 0 || work[wpos - 1] != '/')
            work[wpos++] = '/';
    }
    while (*p && wpos + 1 < sizeof(work))
    {
        work[wpos++] = (*p == '\\') ? '/' : *p;
        p++;
    }
    if (*p != '\0')
    {
        errno = ENAMETOOLONG;
        return 0;
    }
    work[wpos] = '\0';
    char out[4096];
    for (int hops = 0; hops < 40; hops++)
    {
        usize olen = 0;
        out[0] = '/';
        out[1] = '\0';
        olen = 1;
        bool restarted = false;
        usize i = 0;
        while (work[i])
        {
            while (work[i] == '/')
                i++;
            if (!work[i])
                break;
            usize start = i;
            while (work[i] && work[i] != '/')
                i++;
            usize slen = i - start;
            if (slen == 1 && work[start] == '.')
                continue;
            if (slen == 2 && work[start] == '.' && work[start + 1] == '.')
            {
                if (olen > 1)
                {
                    while (olen > 1 && out[olen - 1] != '/')
                        olen--;
                    if (olen > 1)
                        olen--;
                    out[olen] = '\0';
                }
                continue;
            }
            usize prev_len = olen;
            if (olen > 1)
            {
                if (olen + 1 >= sizeof(out))
                {
                    errno = ENAMETOOLONG;
                    return 0;
                }
                out[olen++] = '/';
            }
            if (olen + slen >= sizeof(out))
            {
                errno = ENAMETOOLONG;
                return 0;
            }
            memcpy(out + olen, work + start, slen);
            olen += slen;
            out[olen] = '\0';
            struct stat st;
            if (lstat(out, &st) != 0)
                return 0;
            if (S_ISLNK(st.st_mode))
            {
                char target[4096];
                ssize_t rl = readlink(out, target, sizeof(target) - 1);
                if (rl < 0)
                    return 0;
                target[rl] = '\0';
                char next_work[4096];
                usize npos = 0;
                if (target[0] == '/')
                {
                    if ((usize)rl >= sizeof(next_work))
                    {
                        errno = ENAMETOOLONG;
                        return 0;
                    }
                    memcpy(next_work, target, (usize)rl);
                    npos = (usize)rl;
                }
                else
                {
                    if (prev_len + 1 + (usize)rl >= sizeof(next_work))
                    {
                        errno = ENAMETOOLONG;
                        return 0;
                    }
                    memcpy(next_work, out, prev_len);
                    npos = prev_len;
                    if (npos == 0 || next_work[npos - 1] != '/')
                        next_work[npos++] = '/';
                    memcpy(next_work + npos, target, (usize)rl);
                    npos += (usize)rl;
                }
                if (work[i])
                {
                    usize rem = strlen(work + i);
                    if (npos + rem >= sizeof(next_work))
                    {
                        errno = ENAMETOOLONG;
                        return 0;
                    }
                    memcpy(next_work + npos, work + i, rem);
                    npos += rem;
                }
                next_work[npos] = '\0';
                memcpy(work, next_work, npos + 1);
                restarted = true;
                break;
            }
        }
        if (!restarted)
        {
            struct stat st;
            if (stat(out, &st) != 0)
                return 0;
            char *dst = resolved_path ? resolved_path : (char *)malloc(olen + 1);
            if (!dst)
            {
                errno = ENOMEM;
                return 0;
            }
            memcpy(dst, out, olen + 1);
            return dst;
        }
    }
    errno = ELOOP;
    return 0;
}
static void swap_mem(u8 *a, u8 *b, usize size)
{
    while (size--)
    {
        u8 tmp = *a;
        *a++ = *b;
        *b++ = tmp;
    }
}
static void qsort_range(u8 *base, usize lo, usize hi, usize size, int (*compar)(const void *, const void *))
{
    while (lo < hi)
    {
        if (hi - lo < 16)
        {
            for (usize i = lo + 1; i <= hi; i++)
            {
                for (usize j = i; j > lo; j--)
                {
                    u8 *a = base + (j - 1) * size;
                    u8 *b = base + j * size;
                    if (compar(a, b) <= 0)
                        break;
                    swap_mem(a, b, size);
                }
            }
            return;
        }
        usize mid = lo + ((hi - lo) / 2);
        swap_mem(base + mid * size, base + hi * size, size);
        u8 *pivot = base + hi * size;
        usize i = lo;
        for (usize j = lo; j < hi; j++)
        {
            if (compar(base + j * size, pivot) < 0)
            {
                if (i != j)
                    swap_mem(base + i * size, base + j * size, size);
                i++;
            }
        }
        swap_mem(base + i * size, base + hi * size, size);
        if (i - lo < hi - i)
        {
            if (i > 0 && lo < i - 1)
                qsort_range(base, lo, i - 1, size, compar);
            lo = i + 1;
        }
        else
        {
            if (i + 1 < hi)
                qsort_range(base, i + 1, hi, size, compar);
            if (i == 0)
                break;
            hi = i - 1;
        }
    }
}
void qsort(void *base, unsigned long nmemb, unsigned long size, int (*compar)(const void *, const void *))
{
    if (!base || nmemb < 2 || size == 0 || !compar)
        return;
    qsort_range((u8 *)base, 0, nmemb - 1, size, compar);
}
void *bsearch(const void *key, const void *base, unsigned long nmemb, unsigned long size, int (*compar)(const void *, const void *))
{
    if (!key || !base || nmemb == 0 || size == 0 || !compar)
        return 0;
    usize lo = 0;
    usize hi = nmemb;
    while (lo < hi)
    {
        usize mid = lo + (hi - lo) / 2;
        const void *elem = (const u8 *)base + mid * size;
        int cmp = compar(key, elem);
        if (cmp == 0)
            return (void *)elem;
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return 0;
}
int abs(int j)
{
    return j < 0 ? -j : j;
}
long labs(long j)
{
    return j < 0 ? -j : j;
}
long long llabs(long long j)
{
    return j < 0 ? -j : j;
}
intmax_t imaxabs(intmax_t j)
{
    return j < 0 ? -j : j;
}
div_t div(int numer, int denom)
{
    div_t r = {numer / denom, numer % denom};
    return r;
}
ldiv_t ldiv(long numer, long denom)
{
    ldiv_t r = {numer / denom, numer % denom};
    return r;
}
lldiv_t lldiv(long long numer, long long denom)
{
    lldiv_t r = {numer / denom, numer % denom};
    return r;
}
imaxdiv_t imaxdiv(intmax_t numer, intmax_t denom)
{
    imaxdiv_t r = {numer / denom, numer % denom};
    return r;
}
static u32 next_rand__ = 1;
int rand(void)
{
    next_rand__ = next_rand__ * 1103515245U + 12345U;
    return (int)((next_rand__ / 65536U) % 32768U);
}
void srand(unsigned int seed)
{
    next_rand__ = seed;
}
static u64 posix_rand_state__ = 1ULL;
long random(void)
{
    posix_rand_state__ = posix_rand_state__ * 6364136223846793005ULL + 1442695040888963407ULL;
    return (long)((posix_rand_state__ >> 33) & 0x7FFFFFFFULL);
}
void srandom(unsigned int seed)
{
    posix_rand_state__ = (u64)seed ? (u64)seed : 1ULL;
}
static u16 rand48_x__[3] = {0x330EU, 0xABCDU, 0x1234U};
static u16 rand48_last__[3] = {0, 0, 0};
static u64 rand48_a__ = 0x5DEECE66DULL;
static u16 rand48_c__ = 0xBU;
static u64 step_rand48(u16 xsubi[3])
{
    u64 x = (u64)xsubi[0] | ((u64)xsubi[1] << 16) | ((u64)xsubi[2] << 32);
    x = (x * rand48_a__ + (u64)rand48_c__) & 0xFFFFFFFFFFFFULL;
    xsubi[0] = (u16)(x & 0xFFFFU);
    xsubi[1] = (u16)((x >> 16) & 0xFFFFU);
    xsubi[2] = (u16)((x >> 32) & 0xFFFFU);
    return x;
}
double erand48(unsigned short xsubi[3])
{
    u64 x = step_rand48(xsubi);
    return (double)x * (1.0 / 281474976710656.0);
}
double drand48(void)
{
    return erand48(rand48_x__);
}
long nrand48(unsigned short xsubi[3])
{
    return (long)(step_rand48(xsubi) >> 17);
}
long lrand48(void)
{
    return nrand48(rand48_x__);
}
long jrand48(unsigned short xsubi[3])
{
    i32 v = (i32)(u32)(step_rand48(xsubi) >> 16);
    return (long)v;
}
long mrand48(void)
{
    return jrand48(rand48_x__);
}
void srand48(long seedval)
{
    u32 s = (u32)seedval;
    rand48_x__[0] = 0x330EU;
    rand48_x__[1] = (u16)(s & 0xFFFFU);
    rand48_x__[2] = (u16)((s >> 16) & 0xFFFFU);
    rand48_a__ = 0x5DEECE66DULL;
    rand48_c__ = 0xBU;
}
unsigned short *seed48(unsigned short seed16v[3])
{
    rand48_last__[0] = rand48_x__[0];
    rand48_last__[1] = rand48_x__[1];
    rand48_last__[2] = rand48_x__[2];
    if (seed16v)
    {
        rand48_x__[0] = seed16v[0];
        rand48_x__[1] = seed16v[1];
        rand48_x__[2] = seed16v[2];
    }
    rand48_a__ = 0x5DEECE66DULL;
    rand48_c__ = 0xBU;
    return rand48_last__;
}
void lcong48(unsigned short param[7])
{
    if (!param)
        return;
    rand48_x__[0] = param[0];
    rand48_x__[1] = param[1];
    rand48_x__[2] = param[2];
    rand48_a__ = (u64)param[3] | ((u64)param[4] << 16) | ((u64)param[5] << 32);
    rand48_c__ = param[6];
}
int mblen(const char *s, size_t n)
{
    if (!s)
        return 0;
    if (n == 0 || *s == '\0')
        return 0;
    usize r = mbrlen(s, n, 0);
    return (r == (usize)-1 || r == (usize)-2) ? -1 : (int)r;
}
int mbtowc(wchar_t *pwc, const char *s, size_t n)
{
    if (!s)
        return 0;
    usize r = mbrtowc(pwc, s, n, 0);
    if (r == (usize)-1 || r == (usize)-2)
        return -1;
    return (int)r;
}
int wctomb(char *s, wchar_t wc)
{
    if (!s)
        return 0;
    usize r = wcrtomb(s, wc, 0);
    return (r == (usize)-1) ? -1 : (int)r;
}
size_t mbstowcs(wchar_t *pwcs, const char *s, size_t n)
{
    const char *src = s;
    return mbsrtowcs(pwcs, &src, n, 0);
}
size_t wcstombs(char *s, const wchar_t *pwcs, size_t n)
{
    const wchar_t *src = pwcs;
    return wcsrtombs(s, &src, n, 0);
}
int getloadavg(double loadavg[], int nelem)
{
    (void)loadavg;
    (void)nelem;
    errno = ENOSYS;
    return -1;
}

// end