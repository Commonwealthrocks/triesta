// stdlib.h
// last updated: 27/12/2026
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifndef alloca
#define alloca(size) __builtin_alloca(size)
#endif
#ifndef NULL
#define NULL ((void *)0)
#endif
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 32767
#define MB_CUR_MAX 4
typedef struct
{
    int quot;
    int rem;
} div_t;
typedef struct
{
    long quot;
    long rem;
} ldiv_t;
typedef struct
{
    long long quot;
    long long rem;
} lldiv_t;
#ifdef __cplusplus
extern "C"
{
#endif
    void exit(int status) __attribute__((__noreturn__));
    void _Exit(int status) __attribute__((__noreturn__));
    void abort(void) __attribute__((__noreturn__));
    int atexit(void (*function)(void));
    void *malloc(unsigned long size);
    void free(void *ptr);
    void *calloc(unsigned long nmemb, unsigned long size);
    void *realloc(void *ptr, unsigned long size);
    void *aligned_alloc(size_t alignment, size_t size);
    int posix_memalign(void **memptr, size_t alignment, size_t size);
    void qsort(void *base, unsigned long nmemb, unsigned long size, int (*compar)(const void *, const void *));
    void *bsearch(const void *key, const void *base, unsigned long nmemb, unsigned long size, int (*compar)(const void *, const void *));
    int atoi(const char *str);
    long atol(const char *str);
    long long atoll(const char *str);
    double atof(const char *str);
    long strtol(const char *nptr, char **endptr, int base);
    unsigned long strtoul(const char *nptr, char **endptr, int base);
    long long strtoll(const char *nptr, char **endptr, int base);
    unsigned long long strtoull(const char *nptr, char **endptr, int base);
    double strtod(const char *nptr, char **endptr);
    float strtof(const char *nptr, char **endptr);
    long double strtold(const char *nptr, char **endptr);
    int abs(int j);
    long labs(long j);
    long long llabs(long long j);
    div_t div(int numer, int denom);
    ldiv_t ldiv(long numer, long denom);
    lldiv_t lldiv(long long numer, long long denom);
    int rand(void);
    void srand(unsigned int seed);
    long random(void);
    void srandom(unsigned int seed);
    double drand48(void);
    double erand48(unsigned short xsubi[3]);
    long lrand48(void);
    long nrand48(unsigned short xsubi[3]);
    long mrand48(void);
    long jrand48(unsigned short xsubi[3]);
    void srand48(long seedval);
    unsigned short *seed48(unsigned short seed16v[3]);
    void lcong48(unsigned short param[7]);
    uint32_t arc4random(void);
    void arc4random_buf(void *buf, size_t nbytes);
    uint32_t arc4random_uniform(uint32_t upper_bound);
    int mblen(const char *s, size_t n);
    int mbtowc(wchar_t *pwc, const char *s, size_t n);
    int wctomb(char *s, wchar_t wc);
    size_t mbstowcs(wchar_t *pwcs, const char *s, size_t n);
    size_t wcstombs(char *s, const wchar_t *pwcs, size_t n);
    char *getenv(const char *name);
    int putenv(char *string);
    int setenv(const char *name, const char *value, int overwrite);
    int unsetenv(const char *name);
    extern char **environ;
    int system(const char *command);
    int mkstemp(char *tmpl);
    char *mkdtemp(char *tmpl);
    char *mktemp(char *tmpl);
    char *realpath(const char *path, char *resolved_path);
    const char *getprogname(void);
    void setprogname(const char *progname);
    int getloadavg(double loadavg[], int nelem);
    int posix_openpt(int flags);
    int grantpt(int fd);
    int unlockpt(int fd);
    char *ptsname(int fd);
    int ptsname_r(int fd, char *buf, size_t buflen);
    int __cxa_atexit(void (*func)(void *), void *arg, void *dso_handle);
    void __cxa_finalize(void *dso_handle);
#ifdef __cplusplus
}
#endif

// end