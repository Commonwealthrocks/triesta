// stdio_ext.h
// last updated: 26/12/2026
#pragma once
#include <stdio.h>
#ifdef __cplusplus
extern "C"
{
#endif
    int __freading(FILE *stream);
    int __fwriting(FILE *stream);
    int __freadable(FILE *stream);
    int __fwritable(FILE *stream);
    int __flbf(FILE *stream);
    void __fpurge(FILE *stream);
    void __fseterr(FILE *stream);
    size_t __fpending(FILE *stream);
    size_t __fbufsize(FILE *stream);
    size_t __freadahead(FILE *stream);
    const char *__freadptr(FILE *stream, size_t *sizep);
    void __freadptrinc(FILE *stream, size_t increment);
#ifdef __cplusplus
}
#endif

// end