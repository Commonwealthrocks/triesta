// wchar.c
// last updated: 17/11/2026
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <wchar.h>
#include <wctype.h>
wint_t btowc(int c)
{
    if (c == EOF)
        return WEOF;
    u8 uc = (u8)c;
    return (uc < 128) ? (wint_t)uc : WEOF;
}
int wctob(wint_t c)
{
    return (c < 128) ? (int)c : EOF;
}
int mbsinit(const mbstate_t *ps)
{
    return !ps || ps->__count == 0;
}
size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps)
{
    (void)ps;
    if (!s)
    {
        if (pwc)
            *pwc = 0;
        return 0;
    }
    if (n == 0)
        return (size_t)-2;
    u8 c = (u8)*s;
    if (c == 0)
    {
        if (pwc)
            *pwc = 0;
        return 0;
    }
    if (c < 0x80)
    {
        if (pwc)
            *pwc = (wchar_t)c;
        return 1;
    }
    // minimal UTF-8 decode when complete sequence is available
    u32 cp = c;
    usize need = 1;
    if ((c & 0xE0) == 0xC0)
    {
        cp = c & 0x1F;
        need = 2;
    }
    else if ((c & 0xF0) == 0xE0)
    {
        cp = c & 0x0F;
        need = 3;
    }
    else if ((c & 0xF8) == 0xF0)
    {
        cp = c & 0x07;
        need = 4;
    }
    else
    {
        errno = EILSEQ;
        return (size_t)-1;
    }
    if (n < need)
        return (size_t)-2;
    for (usize i = 1; i < need; i++)
    {
        u8 cc = (u8)s[i];
        if ((cc & 0xC0) != 0x80)
        {
            errno = EILSEQ;
            return (size_t)-1;
        }
        cp = (cp << 6) | (cc & 0x3F);
    }
    if (pwc)
        *pwc = (wchar_t)cp;
    return (size_t)need;
}
size_t mbrlen(const char *s, size_t n, mbstate_t *ps)
{
    return mbrtowc(NULL, s, n, ps);
}
size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps)
{
    (void)ps;
    if (!s)
        return 1;
    u32 u = (u32)wc;
    if (u < 0x80)
    {
        s[0] = (char)u;
        return 1;
    }
    if (u < 0x800)
    {
        s[0] = (char)(0xC0 | (u >> 6));
        s[1] = (char)(0x80 | (u & 0x3F));
        return 2;
    }
    if (u < 0x10000)
    {
        s[0] = (char)(0xE0 | (u >> 12));
        s[1] = (char)(0x80 | ((u >> 6) & 0x3F));
        s[2] = (char)(0x80 | (u & 0x3F));
        return 3;
    }
    if (u <= 0x10FFFF)
    {
        s[0] = (char)(0xF0 | (u >> 18));
        s[1] = (char)(0x80 | ((u >> 12) & 0x3F));
        s[2] = (char)(0x80 | ((u >> 6) & 0x3F));
        s[3] = (char)(0x80 | (u & 0x3F));
        return 4;
    }
    errno = EILSEQ;
    return (size_t)-1;
}
size_t mbsrtowcs(wchar_t *dst, const char **src, size_t len, mbstate_t *ps)
{
    if (!src || !*src)
        return 0;
    const char *s = *src;
    usize count = 0;
    while (!dst || count < len)
    {
        wchar_t wc = 0;
        usize r = mbrtowc(&wc, s, 4, ps);
        if (r == (usize)-1 || r == (usize)-2)
            return (size_t)-1;
        if (dst)
            dst[count] = wc;
        if (wc == 0)
        {
            if (dst)
                *src = NULL;
            break;
        }
        s += r;
        count++;
        if (dst && count == len)
            *src = s;
    }
    return (size_t)count;
}
size_t wcsrtombs(char *dst, const wchar_t **src, size_t len, mbstate_t *ps)
{
    if (!src || !*src)
        return 0;
    const wchar_t *w = *src;
    usize total = 0;
    char tmp[8];
    for (;;)
    {
        usize r = wcrtomb(tmp, *w, ps);
        if (r == (usize)-1)
            return (size_t)-1;
        if (*w == 0)
        {
            if (dst && total < len)
            {
                dst[total] = '\0';
                *src = NULL;
            }
            break;
        }
        if (dst && total + r > len)
        {
            *src = w;
            break;
        }
        if (dst)
            memcpy(dst + total, tmp, r);
        total += r;
        w++;
    }
    return (size_t)total;
}
size_t wcslen(const wchar_t *s)
{
    usize n = 0;
    while (s && s[n])
        n++;
    return (size_t)n;
}
wchar_t *wcscpy(wchar_t *dest, const wchar_t *src)
{
    wchar_t *d = dest;
    while ((*d++ = *src++) != 0)
        ;
    return dest;
}
wchar_t *wcsncpy(wchar_t *dest, const wchar_t *src, size_t n)
{
    usize i = 0;
    for (; i < n && src[i]; i++)
        dest[i] = src[i];
    for (; i < n; i++)
        dest[i] = 0;
    return dest;
}
wchar_t *wcscat(wchar_t *dest, const wchar_t *src)
{
    wcscpy(dest + wcslen(dest), src);
    return dest;
}
wchar_t *wcsncat(wchar_t *dest, const wchar_t *src, size_t n)
{
    usize dlen = wcslen(dest);
    usize i = 0;
    for (; i < n && src[i]; i++)
        dest[dlen + i] = src[i];
    dest[dlen + i] = 0;
    return dest;
}
int wcscmp(const wchar_t *s1, const wchar_t *s2)
{
    while (*s1 && *s1 == *s2)
    {
        s1++;
        s2++;
    }
    return (*s1 < *s2) ? -1 : (*s1 > *s2 ? 1 : 0);
}
int wcsncmp(const wchar_t *s1, const wchar_t *s2, size_t n)
{
    for (usize i = 0; i < n; i++)
    {
        if (s1[i] != s2[i] || s1[i] == 0)
            return (s1[i] < s2[i]) ? -1 : (s1[i] > s2[i] ? 1 : 0);
    }
    return 0;
}
int wcscoll(const wchar_t *s1, const wchar_t *s2)
{
    return wcscmp(s1, s2);
}
size_t wcsxfrm(wchar_t *dest, const wchar_t *src, size_t n)
{
    usize len = wcslen(src);
    if (dest && n > 0)
    {
        usize cpy = (len < n - 1) ? len : (n - 1);
        wmemcpy(dest, src, cpy);
        dest[cpy] = 0;
    }
    return (size_t)len;
}
wchar_t *wcschr(const wchar_t *s, wchar_t c)
{
    while (*s)
    {
        if (*s == c)
            return (wchar_t *)s;
        s++;
    }
    return (c == 0) ? (wchar_t *)s : NULL;
}
wchar_t *wcsrchr(const wchar_t *s, wchar_t c)
{
    const wchar_t *last = NULL;
    do
    {
        if (*s == c)
            last = s;
    } while (*s++);
    return (wchar_t *)last;
}
wchar_t *wcsstr(const wchar_t *haystack, const wchar_t *needle)
{
    if (!*needle)
        return (wchar_t *)haystack;
    usize nlen = wcslen(needle);
    for (; *haystack; haystack++)
    {
        if (*haystack == *needle && wcsncmp(haystack, needle, nlen) == 0)
            return (wchar_t *)haystack;
    }
    return NULL;
}
size_t wcscspn(const wchar_t *s, const wchar_t *reject)
{
    usize i = 0;
    while (s[i] && !wcschr(reject, s[i]))
        i++;
    return (size_t)i;
}
size_t wcsspn(const wchar_t *s, const wchar_t *accept)
{
    usize i = 0;
    while (s[i] && wcschr(accept, s[i]))
        i++;
    return (size_t)i;
}
wchar_t *wcspbrk(const wchar_t *s, const wchar_t *accept)
{
    for (; *s; s++)
    {
        if (wcschr(accept, *s))
            return (wchar_t *)s;
    }
    return NULL;
}
wchar_t *wcstok(wchar_t *str, const wchar_t *delim, wchar_t **ptr)
{
    wchar_t *s = str ? str : (ptr ? *ptr : NULL);
    if (!s)
        return NULL;
    s += wcsspn(s, delim);
    if (*s == 0)
    {
        if (ptr)
            *ptr = NULL;
        return NULL;
    }
    wchar_t *end = s + wcscspn(s, delim);
    if (*end)
    {
        *end = 0;
        if (ptr)
            *ptr = end + 1;
    }
    else if (ptr)
        *ptr = NULL;
    return s;
}
wchar_t *wmemcpy(wchar_t *dest, const wchar_t *src, size_t n)
{
    for (usize i = 0; i < n; i++)
        dest[i] = src[i];
    return dest;
}
wchar_t *wmemmove(wchar_t *dest, const wchar_t *src, size_t n)
{
    if (dest < src)
    {
        for (usize i = 0; i < n; i++)
            dest[i] = src[i];
    }
    else if (dest > src)
    {
        for (usize i = n; i > 0; i--)
            dest[i - 1] = src[i - 1];
    }
    return dest;
}
wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n)
{
    for (usize i = 0; i < n; i++)
        s[i] = c;
    return s;
}
int wmemcmp(const wchar_t *s1, const wchar_t *s2, size_t n)
{
    for (usize i = 0; i < n; i++)
    {
        if (s1[i] != s2[i])
            return (s1[i] < s2[i]) ? -1 : 1;
    }
    return 0;
}
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n)
{
    for (usize i = 0; i < n; i++)
    {
        if (s[i] == c)
            return (wchar_t *)(s + i);
    }
    return NULL;
}
static usize wcs_to_narrow_tmp(const wchar_t *ws, char *out_buf, usize bufsz)
{
    usize i = 0;
    while (ws && ws[i] && i + 1 < bufsz)
    {
        out_buf[i] = (ws[i] >= 0 && ws[i] < 128) ? (char)ws[i] : '?';
        i++;
    }
    out_buf[i] = '\0';
    return i;
}
long wcstol(const wchar_t *nptr, wchar_t **endptr, int base)
{
    char tmp[128];
    wcs_to_narrow_tmp(nptr, tmp, sizeof(tmp));
    char *ep = NULL;
    long r = strtol(tmp, &ep, base);
    if (endptr)
        *endptr = (wchar_t *)nptr + (ep ? (usize)(ep - tmp) : 0);
    return r;
}
i64 wcstoll(const wchar_t *nptr, wchar_t **endptr, int base)
{
    char tmp[128];
    wcs_to_narrow_tmp(nptr, tmp, sizeof(tmp));
    char *ep = NULL;
    i64 r = strtoll(tmp, &ep, base);
    if (endptr)
        *endptr = (wchar_t *)nptr + (ep ? (usize)(ep - tmp) : 0);
    return r;
}
unsigned long wcstoul(const wchar_t *nptr, wchar_t **endptr, int base)
{
    char tmp[128];
    wcs_to_narrow_tmp(nptr, tmp, sizeof(tmp));
    char *ep = NULL;
    unsigned long r = strtoul(tmp, &ep, base);
    if (endptr)
        *endptr = (wchar_t *)nptr + (ep ? (usize)(ep - tmp) : 0);
    return r;
}
u64 wcstoull(const wchar_t *nptr, wchar_t **endptr, int base)
{
    char tmp[128];
    wcs_to_narrow_tmp(nptr, tmp, sizeof(tmp));
    char *ep = NULL;
    u64 r = strtoull(tmp, &ep, base);
    if (endptr)
        *endptr = (wchar_t *)nptr + (ep ? (usize)(ep - tmp) : 0);
    return r;
}
double wcstod(const wchar_t *nptr, wchar_t **endptr)
{
    char tmp[128];
    wcs_to_narrow_tmp(nptr, tmp, sizeof(tmp));
    char *ep = NULL;
    double r = strtod(tmp, &ep);
    if (endptr)
        *endptr = (wchar_t *)nptr + (ep ? (usize)(ep - tmp) : 0);
    return r;
}
float wcstof(const wchar_t *nptr, wchar_t **endptr)
{
    return (float)wcstod(nptr, endptr);
}
long double wcstold(const wchar_t *nptr, wchar_t **endptr)
{
    return (long double)wcstod(nptr, endptr);
}
wint_t fgetwc(FILE *stream)
{
    int c = fgetc(stream);
    return (c == EOF) ? WEOF : (wint_t)(u8)c;
}
wint_t getwc(FILE *stream)
{
    return fgetwc(stream);
}
wint_t getwchar(void)
{
    return fgetwc(stdin);
}
wint_t fputwc(wchar_t wc, FILE *stream)
{
    char buf[8];
    usize n = wcrtomb(buf, wc, NULL);
    if (n == (usize)-1)
        return WEOF;
    for (usize i = 0; i < n; i++)
    {
        if (fputc((u8)buf[i], stream) == EOF)
            return WEOF;
    }
    return (wint_t)wc;
}
wint_t putwc(wchar_t wc, FILE *stream)
{
    return fputwc(wc, stream);
}
wint_t putwchar(wchar_t wc)
{
    return fputwc(wc, stdout);
}
wint_t ungetwc(wint_t wc, FILE *stream)
{
    if (wc == WEOF || wc > 0xFF)
        return WEOF;
    int r = ungetc((int)wc, stream);
    return (r == EOF) ? WEOF : wc;
}
wchar_t *fgetws(wchar_t *ws, int n, FILE *stream)
{
    if (!ws || n <= 0)
        return NULL;
    int i = 0;
    while (i + 1 < n)
    {
        wint_t wc = fgetwc(stream);
        if (wc == WEOF)
        {
            if (i == 0)
                return NULL;
            break;
        }
        ws[i++] = (wchar_t)wc;
        if (wc == L'\n')
            break;
    }
    ws[i] = 0;
    return ws;
}
int fputws(const wchar_t *ws, FILE *stream)
{
    if (!ws)
        return -1;
    while (*ws)
    {
        if (fputwc(*ws++, stream) == WEOF)
            return -1;
    }
    return 0;
}
int fwide(FILE *stream, int mode)
{
    (void)stream;
    return mode;
}
size_t wcsftime(wchar_t *wcs, size_t maxsize, const wchar_t *format, const struct tm *timeptr)
{
    char nfmt[256];
    char nout[256];
    wcs_to_narrow_tmp(format, nfmt, sizeof(nfmt));
    usize n = strftime(nout, sizeof(nout), nfmt, timeptr);
    if (n == 0 || !wcs || maxsize == 0)
        return 0;
    usize i = 0;
    for (; i < n && i + 1 < maxsize; i++)
        wcs[i] = (wchar_t)(u8)nout[i];
    wcs[i] = 0;
    return (size_t)i;
}
int vswprintf(wchar_t *wcs, size_t maxlen, const wchar_t *format, va_list args)
{
    char nfmt[512];
    wcs_to_narrow_tmp(format, nfmt, sizeof(nfmt));
    char *nbuf = malloc(maxlen > 0 ? maxlen : 1);
    if (!nbuf)
        return -1;
    int r = vsnprintf(nbuf, maxlen, nfmt, args);
    if (wcs && maxlen > 0)
    {
        usize i = 0;
        for (; nbuf[i] && i + 1 < maxlen; i++)
            wcs[i] = (wchar_t)(u8)nbuf[i];
        wcs[i] = 0;
    }
    free(nbuf);
    return r;
}
int swprintf(wchar_t *wcs, size_t maxlen, const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    int r = vswprintf(wcs, maxlen, format, args);
    va_end(args);
    return r;
}
int vfwprintf(FILE *stream, const wchar_t *format, va_list args)
{
    char nfmt[512];
    wcs_to_narrow_tmp(format, nfmt, sizeof(nfmt));
    return vfprintf(stream, nfmt, args);
}
int fwprintf(FILE *stream, const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    int r = vfwprintf(stream, format, args);
    va_end(args);
    return r;
}
int vwprintf(const wchar_t *format, va_list args)
{
    return vfwprintf(stdout, format, args);
}
int wprintf(const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    int r = vwprintf(format, args);
    va_end(args);
    return r;
}
int vswscanf(const wchar_t *ws, const wchar_t *format, va_list args)
{
    char ns[512];
    char nfmt[256];
    wcs_to_narrow_tmp(ws, ns, sizeof(ns));
    wcs_to_narrow_tmp(format, nfmt, sizeof(nfmt));
    return vsscanf(ns, nfmt, args);
}
int swscanf(const wchar_t *ws, const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    int r = vswscanf(ws, format, args);
    va_end(args);
    return r;
}
int vfwscanf(FILE *stream, const wchar_t *format, va_list args)
{
    (void)stream;
    (void)format;
    (void)args;
    errno = ENOSYS;
    return EOF;
}
int fwscanf(FILE *stream, const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    int r = vfwscanf(stream, format, args);
    va_end(args);
    return r;
}
int vwscanf(const wchar_t *format, va_list args)
{
    return vfwscanf(stdin, format, args);
}
int wscanf(const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    int r = vwscanf(format, args);
    va_end(args);
    return r;
}
int iswalnum(wint_t wc)
{
    return (wc < 128) ? isalnum((int)wc) : 0;
}
int iswalpha(wint_t wc)
{
    return (wc < 128) ? isalpha((int)wc) : 0;
}
int iswblank(wint_t wc)
{
    return (wc < 128) ? isblank((int)wc) : 0;
}
int iswcntrl(wint_t wc)
{
    return (wc < 128) ? iscntrl((int)wc) : 0;
}
int iswdigit(wint_t wc)
{
    return (wc < 128) ? isdigit((int)wc) : 0;
}
int iswgraph(wint_t wc)
{
    return (wc < 128) ? isgraph((int)wc) : 0;
}
int iswlower(wint_t wc)
{
    return (wc < 128) ? islower((int)wc) : 0;
}
int iswprint(wint_t wc)
{
    return (wc < 128) ? isprint((int)wc) : 0;
}
int iswpunct(wint_t wc)
{
    return (wc < 128) ? ispunct((int)wc) : 0;
}
int iswspace(wint_t wc)
{
    return (wc < 128) ? isspace((int)wc) : 0;
}
int iswupper(wint_t wc)
{
    return (wc < 128) ? isupper((int)wc) : 0;
}
int iswxdigit(wint_t wc)
{
    return (wc < 128) ? isxdigit((int)wc) : 0;
}
wint_t towlower(wint_t wc)
{
    return (wc < 128) ? (wint_t)tolower((int)wc) : wc;
}
wint_t towupper(wint_t wc)
{
    return (wc < 128) ? (wint_t)toupper((int)wc) : wc;
}
wctype_t wctype(const char *name)
{
    if (!name)
        return 0;
    if (strcmp(name, "alnum") == 0)
        return 1;
    if (strcmp(name, "alpha") == 0)
        return 2;
    if (strcmp(name, "blank") == 0)
        return 3;
    if (strcmp(name, "cntrl") == 0)
        return 4;
    if (strcmp(name, "digit") == 0)
        return 5;
    if (strcmp(name, "graph") == 0)
        return 6;
    if (strcmp(name, "lower") == 0)
        return 7;
    if (strcmp(name, "print") == 0)
        return 8;
    if (strcmp(name, "punct") == 0)
        return 9;
    if (strcmp(name, "space") == 0)
        return 10;
    if (strcmp(name, "upper") == 0)
        return 11;
    if (strcmp(name, "xdigit") == 0)
        return 12;
    return 0;
}
int iswctype(wint_t wc, wctype_t desc)
{
    switch (desc)
    {
    case 1:
        return iswalnum(wc);
    case 2:
        return iswalpha(wc);
    case 3:
        return iswblank(wc);
    case 4:
        return iswcntrl(wc);
    case 5:
        return iswdigit(wc);
    case 6:
        return iswgraph(wc);
    case 7:
        return iswlower(wc);
    case 8:
        return iswprint(wc);
    case 9:
        return iswpunct(wc);
    case 10:
        return iswspace(wc);
    case 11:
        return iswupper(wc);
    case 12:
        return iswxdigit(wc);
    default:
        return 0;
    }
}
wctrans_t wctrans(const char *name)
{
    if (!name)
        return 0;
    if (strcmp(name, "tolower") == 0)
        return 1;
    if (strcmp(name, "toupper") == 0)
        return 2;
    return 0;
}
wint_t towctrans(wint_t wc, wctrans_t desc)
{
    if (desc == 1)
        return towlower(wc);
    if (desc == 2)
        return towupper(wc);
    return wc;
}
int wcwidth(wchar_t c)
{
    if (c == 0)
        return 0;
    if ((c >= 0 && c < 32) || (c >= 0x7f && c < 0xa0))
        return -1;
    if ((c >= 0x0300 && c <= 0x036f) || (c >= 0x200b && c <= 0x200f) || (c >= 0xfe00 && c <= 0xfe0f))
        return 0;
    if ((c >= 0x1100 && c <= 0x115f) || (c >= 0x2e80 && c <= 0xa4cf) || (c >= 0xac00 && c <= 0xd7a3) || (c >= 0xf900 && c <= 0xfaff) || (c >= 0xfe10 && c <= 0xfe19) || (c >= 0xfe30 && c <= 0xfe6f) || (c >= 0xff00 && c <= 0xff60) || (c >= 0xffe0 && c <= 0xffe6) || (c >= 0x1f300 && c <= 0x1faff))
        return 2;
    return 1;
}
int wcswidth(const wchar_t *s, size_t n)
{
    if (!s)
        return 0;
    int total = 0;
    for (usize i = 0; i < n && s[i]; i++)
    {
        int w = wcwidth(s[i]);
        if (w < 0)
            return -1;
        total += w;
    }
    return total;
}

// end