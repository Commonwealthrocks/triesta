// stdio_ext.c
// last updated: 28/11/2026
#include "stdio_internal.h"
#include <stdio_ext.h>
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

// end