// stdio_ext.c
// last updated: 26/12/2026
#include "stdio_internal.h"
#include <errno.h>
#include <stdio_ext.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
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
size_t __fbufsize(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    return (f->flags_ & _F_UNBUF) ? 1UL : (size_t)BUFSIZ;
}
size_t __freadahead(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || f->last_op_ == _OP_WRITE)
        return 0;
    size_t n = 0;
    if (f->last_op_ == _OP_READ && f->buf_len_ > f->buf_pos_)
        n += (size_t)(f->buf_len_ - f->buf_pos_);
    if (f->ungetc_ch_ >= 0)
        n++;
    return n;
}
const char *__freadptr(FILE *stream, size_t *sizep)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || f->last_op_ != _OP_READ || f->ungetc_ch_ >= 0 || f->buf_len_ <= f->buf_pos_)
        return 0;
    if (sizep)
        *sizep = (size_t)(f->buf_len_ - f->buf_pos_);
    return (const char *)(f->buf_ + f->buf_pos_);
}
void __freadptrinc(FILE *stream, size_t increment)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || f->last_op_ != _OP_READ)
        return;
    int avail = (f->buf_len_ > f->buf_pos_) ? (f->buf_len_ - f->buf_pos_) : 0;
    if (increment >= (size_t)avail)
        f->buf_pos_ = f->buf_len_;
    else
        f->buf_pos_ += (int)increment;
}
ssize_t getdelim(char **lineptr, size_t *n, int delim, FILE *stream)
{
    if (!lineptr || !n || !stream)
    {
        errno = EINVAL;
        return -1;
    }
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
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
    flockfile(f);
    if (!(f->flags_ & _F_READ))
    {
        funlockfile(f);
        errno = EBADF;
        return -1;
    }
    if (f->last_op_ == _OP_WRITE)
        __stdio_flush_write_locked(f);
    f->last_op_ = _OP_READ;
    size_t pos = 0;
    if (f->ungetc_ch_ >= 0)
    {
        int ch = f->ungetc_ch_;
        f->ungetc_ch_ = -1;
        f->flags_ &= ~_F_EOF;
        if (pos + 2 > *n)
        {
            size_t new_cap = (*n < 64) ? 128 : (*n * 2);
            char *nb = (char *)realloc(*lineptr, new_cap);
            if (!nb)
            {
                funlockfile(f);
                errno = ENOMEM;
                return -1;
            }
            *lineptr = nb;
            *n = new_cap;
        }
        (*lineptr)[pos++] = (char)ch;
        if (ch == (unsigned char)delim)
        {
            (*lineptr)[pos] = '\0';
            funlockfile(f);
            return (ssize_t)pos;
        }
    }
    unsigned char udelim = (unsigned char)delim;
    for (;;)
    {
        int avail = f->buf_len_ - f->buf_pos_;
        if (avail <= 0)
        {
            if (f == &__stdio_stdin && __stdio_stdout.buf_pos_ > 0)
            {
                flockfile(&__stdio_stdout);
                __stdio_flush_write_locked(&__stdio_stdout);
                funlockfile(&__stdio_stdout);
            }
            int req = (f->flags_ & _F_UNBUF) ? 1 : (int)sizeof(f->buf_);
            int nr = read(f->fd_, (char *)f->buf_, req);
            if (nr == 0)
            {
                f->flags_ |= _F_EOF;
                break;
            }
            if (nr < 0)
            {
                f->flags_ |= _F_ERR;
                if (pos == 0)
                {
                    funlockfile(f);
                    return -1;
                }
                break;
            }
            f->buf_pos_ = 0;
            f->buf_len_ = nr;
            avail = nr;
        }
        u8 *p = f->buf_ + f->buf_pos_;
        void *hit = memchr(p, udelim, (size_t)avail);
        size_t take = hit ? (size_t)((const u8 *)hit - p + 1) : (size_t)avail;
        if (pos + take + 1 > *n)
        {
            size_t new_cap = (*n) * 2;
            while (new_cap < pos + take + 1)
            {
                if (new_cap > ((size_t)-1) / 2)
                {
                    new_cap = pos + take + 1;
                    break;
                }
                new_cap *= 2;
            }
            char *nb = (char *)realloc(*lineptr, new_cap);
            if (!nb)
            {
                funlockfile(f);
                errno = ENOMEM;
                return -1;
            }
            *lineptr = nb;
            *n = new_cap;
        }
        memcpy(*lineptr + pos, p, take);
        pos += take;
        f->buf_pos_ += (int)take;
        if (hit)
            break;
    }
    if (pos == 0)
    {
        funlockfile(f);
        return -1;
    }
    (*lineptr)[pos] = '\0';
    funlockfile(f);
    return (ssize_t)pos;
}
ssize_t getline(char **lineptr, size_t *n, FILE *stream)
{
    return getdelim(lineptr, n, '\n', stream);
}

// end