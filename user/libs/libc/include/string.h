// string.h
// last updated: 26/12/2026
#pragma once
#include <stddef.h>
#include <strings.h>
#ifdef __cplusplus
extern "C"
{
#endif
    void *memcpy(void *dest, const void *src, size_t n);
    void *memmove(void *dest, const void *src, size_t n);
    void *memset(void *s, int c, size_t n);
    void *explicit_memset(void *s, int c, size_t n);
    void explicit_bzero(void *s, size_t n);
    int memcmp(const void *s1, const void *s2, size_t n);
    void *memchr(const void *s, int c, size_t n);
    void *memrchr(const void *s, int c, size_t n);
    size_t strlen(const char *s);
    size_t strnlen(const char *s, size_t maxlen);
    char *strcpy(char *dest, const char *src);
    char *strncpy(char *dest, const char *src, size_t n);
    size_t strlcpy(char *dest, const char *src, size_t size);
    size_t strlcat(char *dest, const char *src, size_t size);
    char *stpcpy(char *dest, const char *src);
    char *stpncpy(char *dest, const char *src, size_t n);
    int strcmp(const char *s1, const char *s2);
    int strncmp(const char *s1, const char *s2, size_t n);
    int strcoll(const char *s1, const char *s2);
    size_t strxfrm(char *dest, const char *src, size_t n);
    char *strcat(char *dest, const char *src);
    char *strncat(char *dest, const char *src, size_t n);
    char *strstr(const char *haystack, const char *needle);
    char *strchr(const char *s, int c);
    char *strrchr(const char *s, int c);
    size_t strspn(const char *s, const char *accept);
    size_t strcspn(const char *s, const char *reject);
    char *strpbrk(const char *s, const char *accept);
    char *strtok(char *str, const char *delim);
    char *strtok_r(char *str, const char *delim, char **saveptr);
    char *strdup(const char *s);
    char *strndup(const char *s, size_t n);
    char *strerror(int errnum);
    int strerror_r(int errnum, char *buf, size_t buflen);
    char *strsignal(int sig);
#ifdef __cplusplus
}
#endif

// end