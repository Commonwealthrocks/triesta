// stdio_ext.c
// last updated: 29/11/2026
#include "stdio_internal.h"
#include <errno.h>
#include <stdio_ext.h>
#include <stdlib.h>
int __freading(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    if ((f->flags_ & (_F_READ | _F_WRITE)) == _F_READ)
        return 1;
    return f->last_op_ == _OP_READ;
}
int __fwriting(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    if ((f->flags_ & (_F_READ | _F_WRITE)) == _F_WRITE)
        return 1;
    return f->last_op_ == _OP_WRITE;
}
int __freadable(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    return (f->flags_ & _F_READ) != 0;
}
int __fwritable(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    return (f->flags_ & _F_WRITE) != 0;
}
int __flbf(FILE *stream)
{
    (void)stream;
    return 0;
}
void __fpurge(FILE *stream)
{
    (void)fpurge(stream);
}
void __fseterr(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (f)
        f->flags_ |= _F_ERR;
}
size_t __fpending(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || f->last_op_ != _OP_WRITE)
        return 0;
    return (size_t)f->buf_pos_;
}
ssize_t getdelim(char **lineptr, size_t *n, int delim, FILE *stream)
{
    if (!lineptr || !n || !stream)
    {
        errno = EINVAL;
        return -1;
    }
    if (!*lineptr || *n == 0)
    {
        size_t init_cap = 128;
        char *buf = (char *)malloc(init_cap);
        if (!buf)
        {
            errno = ENOMEM;
            return -1;
        }
        *lineptr = buf;
        *n = init_cap;
    }
    size_t pos = 0;
    for (;;)
    {
        int ch = fgetc(stream);
        if (ch == EOF)
        {
            if (pos == 0)
                return -1;
            break;
        }
        if (pos + 2 > *n)
        {
            size_t new_cap = (*n) * 2;
            if (new_cap < pos + 2)
                new_cap = pos + 2;
            char *nb = (char *)realloc(*lineptr, new_cap);
            if (!nb)
            {
                errno = ENOMEM;
                return -1;
            }
            *lineptr = nb;
            *n = new_cap;
        }
        (*lineptr)[pos++] = (char)ch;
        if (ch == delim)
            break;
    }
    (*lineptr)[pos] = '\0';
    return (ssize_t)pos;
}
ssize_t getline(char **lineptr, size_t *n, FILE *stream)
{
    return getdelim(lineptr, n, '\n', stream);
}

// end