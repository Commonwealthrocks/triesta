// stdio_file.c
// last updated: 26/12/2026
#include "stdio_internal.h"
#include "../tcb.h"
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
struct _FILE __stdio_stdin = {0, _F_READ | _F_STATIC, -1, 0, 0, _OP_NONE, 0, 0, 0, 1, {0}};
struct _FILE __stdio_stdout = {1, _F_WRITE | _F_STATIC, -1, 0, 0, _OP_NONE, 0, 0, 0, 1, {0}};
struct _FILE __stdio_stderr = {2, _F_WRITE | _F_STATIC | _F_UNBUF, -1, 0, 0, _OP_NONE, 0, 0, 0, 1, {0}};
static int stdout_buf_mode__ = -1;
static unsigned long cur_owner_id(void)
{
    return (unsigned long)(uintptr_t)__libc_cur_tcb();
}
void flockfile(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return;
    unsigned long me = cur_owner_id();
    if (__atomic_load_n(&f->lock_state_, __ATOMIC_ACQUIRE) != 0 &&
        __atomic_load_n(&f->lock_owner_, __ATOMIC_RELAXED) == me)
    {
        f->lock_depth_++;
        return;
    }
    while (__atomic_exchange_n(&f->lock_state_, 1, __ATOMIC_ACQUIRE) != 0)
        while (__atomic_load_n(&f->lock_state_, __ATOMIC_RELAXED) != 0)
            sched_yield();
    __atomic_store_n(&f->lock_owner_, me, __ATOMIC_RELAXED);
    f->lock_depth_ = 1;
}
int ftrylockfile(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return -1;
    unsigned long me = cur_owner_id();
    if (__atomic_load_n(&f->lock_state_, __ATOMIC_ACQUIRE) != 0 &&
        __atomic_load_n(&f->lock_owner_, __ATOMIC_RELAXED) == me)
    {
        f->lock_depth_++;
        return 0;
    }
    if (__atomic_exchange_n(&f->lock_state_, 1, __ATOMIC_ACQUIRE) == 0)
    {
        __atomic_store_n(&f->lock_owner_, me, __ATOMIC_RELAXED);
        f->lock_depth_ = 1;
        return 0;
    }
    return -1;
}
void funlockfile(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return;
    if (f->lock_depth_ > 1)
    {
        f->lock_depth_--;
        return;
    }
    f->lock_depth_ = 0;
    __atomic_store_n(&f->lock_owner_, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&f->lock_state_, 0, __ATOMIC_RELEASE);
}
static void reset_file_lock(struct _FILE *f)
{
    f->lock_depth_ = 0;
    __atomic_store_n(&f->lock_owner_, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&f->lock_state_, 0, __ATOMIC_RELAXED);
}
static bool is_stdout_linebuf(void)
{
    if (stdout_buf_mode__ < 0)
        stdout_buf_mode__ = isatty(__stdio_stdout.fd_) ? _IOLBF : _IOFBF;
    return stdout_buf_mode__ == _IOLBF;
}
#define MAX_STREAM_TRACK 1024
static struct _FILE *open_streams__[MAX_STREAM_TRACK];
static volatile int streams_lock__ = 0;
static inline void lock_streams(void)
{
    while (__atomic_test_and_set(&streams_lock__, __ATOMIC_ACQUIRE))
        __asm__ __volatile__("pause");
}
static inline void unlock_streams(void)
{
    __atomic_clear(&streams_lock__, __ATOMIC_RELEASE);
}
void __libc_stdio_atfork_prepare(void)
{
    lock_streams();
    flockfile(&__stdio_stdin);
    flockfile(&__stdio_stdout);
    flockfile(&__stdio_stderr);
    for (int i = 0; i < MAX_STREAM_TRACK; i++)
    {
        if (open_streams__[i])
            flockfile(open_streams__[i]);
    }
}
void __libc_stdio_atfork_parent(void)
{
    for (int i = MAX_STREAM_TRACK - 1; i >= 0; i--)
    {
        if (open_streams__[i])
            funlockfile(open_streams__[i]);
    }
    funlockfile(&__stdio_stderr);
    funlockfile(&__stdio_stdout);
    funlockfile(&__stdio_stdin);
    unlock_streams();
}
void __libc_stdio_atfork_child(void)
{
    reset_file_lock(&__stdio_stdin);
    reset_file_lock(&__stdio_stdout);
    reset_file_lock(&__stdio_stderr);
    for (int i = 0; i < MAX_STREAM_TRACK; i++)
    {
        if (open_streams__[i])
            reset_file_lock(open_streams__[i]);
    }
    __atomic_store_n(&streams_lock__, 0, __ATOMIC_RELAXED);
}
struct _FILE *__stdio_resolve_file(FILE *stream)
{
    if (stream == &__stdio_stdin || stream == (FILE *)0)
        return &__stdio_stdin;
    if (stream == &__stdio_stdout || stream == (FILE *)1)
        return &__stdio_stdout;
    if (stream == &__stdio_stderr || stream == (FILE *)2)
        return &__stdio_stderr;
    return (struct _FILE *)stream;
}
static void track_stream(struct _FILE *f)
{
    lock_streams();
    for (int i = 0; i < MAX_STREAM_TRACK; i++)
    {
        if (!open_streams__[i])
        {
            open_streams__[i] = f;
            break;
        }
    }
    unlock_streams();
}
static void untrack_stream(struct _FILE *f)
{
    lock_streams();
    for (int i = 0; i < MAX_STREAM_TRACK; i++)
    {
        if (open_streams__[i] == f)
        {
            open_streams__[i] = 0;
            break;
        }
    }
    unlock_streams();
}
int __stdio_flush_write_locked(struct _FILE *f)
{
    if (!f || !(f->flags_ & _F_WRITE))
        return 0;
    if (f->last_op_ == _OP_WRITE && f->buf_pos_ > 0)
    {
        int written = 0;
        while (written < f->buf_pos_)
        {
            int w = write(f->fd_, f->buf_ + written, f->buf_pos_ - written);
            if (w <= 0)
            {
                f->flags_ |= _F_ERR;
                f->buf_pos_ = 0;
                return EOF;
            }
            written += w;
        }
        f->buf_pos_ = 0;
    }
    return 0;
}
static int flush_write_buf(struct _FILE *f)
{
    return __stdio_flush_write_locked(f);
}
static int flush_stream(struct _FILE *f)
{
    if (!f)
        return 0;
    if (f->last_op_ == _OP_READ)
    {
        off_t unread = (off_t)(f->buf_len_ - f->buf_pos_) + (f->ungetc_ch_ >= 0 ? 1 : 0);
        if (unread > 0)
        {
            if (lseek(f->fd_, -unread, SEEK_CUR) < 0)
                return 0;
        }
        f->buf_pos_ = 0;
        f->buf_len_ = 0;
        f->ungetc_ch_ = -1;
        f->last_op_ = _OP_NONE;
        return 0;
    }
    int rc = flush_write_buf(f);
    f->last_op_ = _OP_NONE;
    return rc;
}
int fflush(FILE *stream)
{
    if (!stream)
    {
        flockfile(&__stdio_stdout);
        flush_stream(&__stdio_stdout);
        funlockfile(&__stdio_stdout);
        flockfile(&__stdio_stderr);
        flush_stream(&__stdio_stderr);
        funlockfile(&__stdio_stderr);
        struct _FILE *snap[MAX_STREAM_TRACK];
        int cnt = 0;
        lock_streams();
        for (int i = 0; i < MAX_STREAM_TRACK; i++)
        {
            if (open_streams__[i])
            {
                __atomic_add_fetch(&open_streams__[i]->refcount_, 1, __ATOMIC_ACQ_REL);
                snap[cnt++] = open_streams__[i];
            }
        }
        unlock_streams();
        for (int i = 0; i < cnt; i++)
        {
            flockfile(snap[i]);
            if (snap[i]->fd_ >= 0 && snap[i]->last_op_ == _OP_WRITE)
                flush_stream(snap[i]);
            funlockfile(snap[i]);
            if (__atomic_sub_fetch(&snap[i]->refcount_, 1, __ATOMIC_ACQ_REL) == 0)
                free(snap[i]);
        }
        return 0;
    }
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    flockfile(f);
    int rc = flush_stream(f);
    funlockfile(f);
    return rc;
}
static void flush_exit_one(struct _FILE *f)
{
    if (!f)
        return;
    for (int tries = 0; tries < 64; tries++)
    {
        if (ftrylockfile(f) == 0)
        {
            if (f->fd_ >= 0 && f->last_op_ == _OP_WRITE)
                flush_stream(f);
            funlockfile(f);
            return;
        }
        sched_yield();
    }
}
void __stdio_flush_exit(void)
{
    flush_exit_one(&__stdio_stdout);
    flush_exit_one(&__stdio_stderr);
    bool is_locked = false;
    for (int tries = 0; tries < 64; tries++)
    {
        if (!__atomic_test_and_set(&streams_lock__, __ATOMIC_ACQUIRE))
        {
            is_locked = true;
            break;
        }
        sched_yield();
    }
    if (!is_locked)
        return;
    for (int i = 0; i < MAX_STREAM_TRACK; i++)
    {
        struct _FILE *f = open_streams__[i];
        if (f && f->fd_ >= 0 && f->last_op_ == _OP_WRITE && ftrylockfile(f) == 0)
        {
            flush_stream(f);
            funlockfile(f);
        }
    }
    unlock_streams();
}
int fpurge(FILE *stream)
{
    if (!stream)
    {
        errno = EINVAL;
        return EOF;
    }
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
    {
        errno = EBADF;
        return EOF;
    }
    flockfile(f);
    f->ungetc_ch_ = -1;
    f->buf_pos_ = 0;
    f->buf_len_ = 0;
    f->last_op_ = _OP_NONE;
    funlockfile(f);
    return 0;
}
static int parse_fopen_mode(const char *mode, int *out_open_flags, int *out_file_flags)
{
    if (!mode || !mode[0])
        return -1;
    int plus = 0;
    for (int i = 1; mode[i]; i++)
    {
        if (mode[i] == '+')
            plus = 1;
    }
    if (mode[0] == 'r')
    {
        *out_open_flags = plus ? O_RDWR : O_RDONLY;
        *out_file_flags = plus ? (_F_READ | _F_WRITE) : _F_READ;
        return 0;
    }
    if (mode[0] == 'w')
    {
        *out_open_flags = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC;
        *out_file_flags = plus ? (_F_READ | _F_WRITE) : _F_WRITE;
        return 0;
    }
    if (mode[0] == 'a')
    {
        *out_open_flags = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND;
        *out_file_flags = plus ? (_F_READ | _F_WRITE) : _F_WRITE;
        return 0;
    }
    return -1;
}
FILE *fdopen(int fd, const char *mode)
{
    int open_flags = 0;
    int file_flags = 0;
    if (fd < 0 || parse_fopen_mode(mode, &open_flags, &file_flags) != 0)
    {
        errno = EINVAL;
        return 0;
    }
    (void)open_flags;
    struct _FILE *f = (struct _FILE *)malloc(sizeof(struct _FILE));
    if (!f)
    {
        errno = ENOMEM;
        return 0;
    }
    f->fd_ = fd;
    f->flags_ = file_flags;
    f->ungetc_ch_ = -1;
    f->buf_pos_ = 0;
    f->buf_len_ = 0;
    f->last_op_ = _OP_NONE;
    f->lock_state_ = 0;
    f->lock_depth_ = 0;
    f->lock_owner_ = 0;
    f->refcount_ = 1;
    track_stream(f);
    return f;
}
FILE *fopen(const char *pathname, const char *mode)
{
    int open_flags = 0;
    int file_flags = 0;
    if (!pathname || parse_fopen_mode(mode, &open_flags, &file_flags) != 0)
    {
        errno = EINVAL;
        return 0;
    }
    int fd = open(pathname, open_flags, 0644);
    if (fd < 0)
        return 0;
    FILE *f = fdopen(fd, mode);
    if (!f)
        close(fd);
    return f;
}
FILE *freopen(const char *pathname, const char *mode, FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || !pathname)
    {
        errno = EINVAL;
        return 0;
    }
    flockfile(f);
    flush_write_buf(f);
    if (f->fd_ >= 0 && !(f->flags_ & _F_STATIC))
        close(f->fd_);
    int open_flags = 0;
    int file_flags = 0;
    if (parse_fopen_mode(mode, &open_flags, &file_flags) != 0)
    {
        funlockfile(f);
        errno = EINVAL;
        return 0;
    }
    int fd = open(pathname, open_flags, 0644);
    if (fd < 0)
    {
        funlockfile(f);
        return 0;
    }
    if (f->flags_ & _F_STATIC)
    {
        if (fd != f->fd_)
        {
            if (dup2(fd, f->fd_) < 0)
            {
                close(fd);
                funlockfile(f);
                return 0;
            }
            close(fd);
        }
        f->flags_ = file_flags | _F_STATIC;
        if (f == &__stdio_stderr)
            f->flags_ |= _F_UNBUF;
    }
    else
    {
        f->fd_ = fd;
        f->flags_ = file_flags;
    }
    f->ungetc_ch_ = -1;
    f->buf_pos_ = 0;
    f->buf_len_ = 0;
    f->last_op_ = _OP_NONE;
    funlockfile(f);
    return stream;
}
int fclose(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return EOF;
    if (!(f->flags_ & _F_STATIC))
        untrack_stream(f);
    flockfile(f);
    int err = flush_write_buf(f);
    int r = (f->fd_ >= 0) ? close(f->fd_) : 0;
    if (!(f->flags_ & _F_STATIC))
    {
        f->fd_ = -1;
        funlockfile(f);
        if (__atomic_sub_fetch(&f->refcount_, 1, __ATOMIC_ACQ_REL) == 0)
            free(f);
    }
    else
    {
        f->buf_pos_ = 0;
        f->buf_len_ = 0;
        f->ungetc_ch_ = -1;
        funlockfile(f);
    }
    return (err == EOF || r < 0) ? EOF : 0;
}
static int fgetc_unlocked__(struct _FILE *f)
{
    if (!f || !(f->flags_ & _F_READ))
        return EOF;
    if (f->last_op_ == _OP_WRITE)
        flush_write_buf(f);
    f->last_op_ = _OP_READ;
    if (f->ungetc_ch_ >= 0)
    {
        int c = f->ungetc_ch_;
        f->ungetc_ch_ = -1;
        f->flags_ &= ~_F_EOF;
        return c;
    }
    if (f->buf_pos_ >= f->buf_len_)
    {
        if (f == &__stdio_stdin && __stdio_stdout.buf_pos_ > 0)
        {
            flockfile(&__stdio_stdout);
            flush_write_buf(&__stdio_stdout);
            funlockfile(&__stdio_stdout);
        }
        int req = (f->flags_ & _F_UNBUF) ? 1 : (int)sizeof(f->buf_);
        int n = read(f->fd_, (char *)f->buf_, req);
        if (n == 0)
        {
            f->flags_ |= _F_EOF;
            return EOF;
        }
        if (n < 0)
        {
            f->flags_ |= _F_ERR;
            return EOF;
        }
        f->buf_pos_ = 0;
        f->buf_len_ = n;
    }
    return (unsigned char)f->buf_[f->buf_pos_++];
}
int getc_unlocked(FILE *stream)
{
    return fgetc_unlocked__(__stdio_resolve_file(stream));
}
int getchar_unlocked(void)
{
    return fgetc_unlocked__(&__stdio_stdin);
}
int fgetc(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return EOF;
    flockfile(f);
    int c = fgetc_unlocked__(f);
    funlockfile(f);
    return c;
}
int getc(FILE *stream)
{
    return fgetc(stream);
}
int getchar(void)
{
    return fgetc(stdin);
}
int ungetc(int c, FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || c == EOF)
        return EOF;
    flockfile(f);
    if (f->ungetc_ch_ >= 0)
    {
        funlockfile(f);
        return EOF;
    }
    f->ungetc_ch_ = (unsigned char)c;
    f->flags_ &= ~_F_EOF;
    int res = f->ungetc_ch_;
    funlockfile(f);
    return res;
}
char *fgets(char *s, int size, FILE *stream)
{
    if (!s || size <= 0)
        return 0;
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    flockfile(f);
    if (!(f->flags_ & _F_READ))
    {
        funlockfile(f);
        return 0;
    }
    if (f->last_op_ == _OP_WRITE)
        flush_write_buf(f);
    f->last_op_ = _OP_READ;
    int i = 0;
    int lim = size - 1;
    if (i < lim && f->ungetc_ch_ >= 0)
    {
        int c = f->ungetc_ch_;
        f->ungetc_ch_ = -1;
        f->flags_ &= ~_F_EOF;
        s[i++] = (char)c;
        if (c == '\n')
        {
            s[i] = '\0';
            funlockfile(f);
            return s;
        }
    }
    while (i < lim)
    {
        int avail = f->buf_len_ - f->buf_pos_;
        if (avail <= 0)
        {
            if (f == &__stdio_stdin && __stdio_stdout.buf_pos_ > 0)
            {
                flockfile(&__stdio_stdout);
                flush_write_buf(&__stdio_stdout);
                funlockfile(&__stdio_stdout);
            }
            int req = (f->flags_ & _F_UNBUF) ? 1 : (int)sizeof(f->buf_);
            int n = read(f->fd_, (char *)f->buf_, req);
            if (n == 0)
            {
                f->flags_ |= _F_EOF;
                break;
            }
            if (n < 0)
            {
                f->flags_ |= _F_ERR;
                break;
            }
            f->buf_pos_ = 0;
            f->buf_len_ = n;
            avail = n;
        }
        int want = lim - i;
        if (want > avail)
            want = avail;
        u8 *p = f->buf_ + f->buf_pos_;
        void *nl = memchr(p, '\n', (size_t)want);
        int take = nl ? (int)((const u8 *)nl - p + 1) : want;
        memcpy(s + i, p, (size_t)take);
        f->buf_pos_ += take;
        i += take;
        if (nl)
            break;
    }
    if (i == 0)
    {
        funlockfile(f);
        return 0;
    }
    s[i] = '\0';
    funlockfile(f);
    return s;
}
static void discard_read_buf(struct _FILE *f)
{
    long long unread = (long long)(f->buf_len_ - f->buf_pos_) + (f->ungetc_ch_ >= 0 ? 1 : 0);
    if (unread > 0)
        lseek(f->fd_, -unread, SEEK_CUR);
    f->buf_pos_ = 0;
    f->buf_len_ = 0;
    f->ungetc_ch_ = -1;
}
static int fputc_unlocked__(int c, struct _FILE *f)
{
    if (!f || !(f->flags_ & _F_WRITE))
        return EOF;
    if (f->last_op_ == _OP_READ)
        discard_read_buf(f);
    f->last_op_ = _OP_WRITE;
    unsigned char ch = (unsigned char)c;
    if (f->flags_ & _F_UNBUF)
    {
        if (write(f->fd_, &ch, 1) != 1)
        {
            f->flags_ |= _F_ERR;
            return EOF;
        }
        return ch;
    }
    if (f->buf_pos_ >= (int)sizeof(f->buf_))
    {
        if (flush_write_buf(f) == EOF)
            return EOF;
    }
    f->buf_[f->buf_pos_++] = ch;
    if ((f == &__stdio_stdout && ch == '\n' && is_stdout_linebuf()) || f->buf_pos_ >= (int)sizeof(f->buf_))
    {
        if (flush_write_buf(f) == EOF)
            return EOF;
    }
    return ch;
}
int putc_unlocked(int c, FILE *stream)
{
    return fputc_unlocked__(c, __stdio_resolve_file(stream));
}
int putchar_unlocked(int c)
{
    return fputc_unlocked__(c, &__stdio_stdout);
}
int fputc(int c, FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return EOF;
    flockfile(f);
    int r = fputc_unlocked__(c, f);
    funlockfile(f);
    return r;
}
int putc(int c, FILE *stream)
{
    return fputc(c, stream);
}
int putchar(int c)
{
    return fputc(c, stdout);
}
int fputs(const char *s, FILE *stream)
{
    if (!s)
        return EOF;
    usize len = strlen(s);
    if (len == 0)
        return 0;
    return (fwrite(s, 1, len, stream) == len) ? 0 : EOF;
}
int puts(const char *s)
{
    flockfile(stdout);
    int rc = 0;
    if (fputs(s, stdout) == EOF || fputc_unlocked__('\n', &__stdio_stdout) == EOF)
        rc = EOF;
    funlockfile(stdout);
    return rc;
}
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || !ptr || size == 0 || nmemb == 0)
        return 0;
    flockfile(f);
    if (!(f->flags_ & _F_READ))
    {
        funlockfile(f);
        return 0;
    }
    if (nmemb > ((size_t)-1) / size)
    {
        f->flags_ |= _F_ERR;
        funlockfile(f);
        errno = EOVERFLOW;
        return 0;
    }
    if (f->last_op_ == _OP_WRITE)
        flush_write_buf(f);
    f->last_op_ = _OP_READ;
    size_t total = size * nmemb;
    size_t done = 0;
    unsigned char *dst = (unsigned char *)ptr;
    if (f->ungetc_ch_ >= 0 && done < total)
    {
        dst[done++] = (unsigned char)f->ungetc_ch_;
        f->ungetc_ch_ = -1;
    }
    while (done < total)
    {
        int avail = f->buf_len_ - f->buf_pos_;
        if (avail > 0)
        {
            size_t take = (total - done < (size_t)avail) ? (total - done) : (size_t)avail;
            memcpy(dst + done, f->buf_ + f->buf_pos_, take);
            f->buf_pos_ += (int)take;
            done += take;
        }
        else if ((f->flags_ & _F_UNBUF) || total - done >= sizeof(f->buf_))
        {
            size_t chunk = total - done;
            if (chunk > 0x7FFF0000U)
                chunk = 0x7FFF0000U;
            int n = read(f->fd_, (char *)(dst + done), (int)chunk);
            if (n == 0)
            {
                f->flags_ |= _F_EOF;
                break;
            }
            if (n < 0)
            {
                f->flags_ |= _F_ERR;
                break;
            }
            done += (size_t)n;
        }
        else
        {
            int n = read(f->fd_, (char *)f->buf_, sizeof(f->buf_));
            if (n == 0)
            {
                f->flags_ |= _F_EOF;
                break;
            }
            if (n < 0)
            {
                f->flags_ |= _F_ERR;
                break;
            }
            f->buf_pos_ = 0;
            f->buf_len_ = n;
        }
    }
    funlockfile(f);
    return done / size;
}
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || !ptr || size == 0 || nmemb == 0)
        return 0;
    flockfile(f);
    if (!(f->flags_ & _F_WRITE))
    {
        funlockfile(f);
        return 0;
    }
    if (nmemb > ((size_t)-1) / size)
    {
        f->flags_ |= _F_ERR;
        funlockfile(f);
        errno = EOVERFLOW;
        return 0;
    }
    if (f->last_op_ == _OP_READ)
        discard_read_buf(f);
    f->last_op_ = _OP_WRITE;
    size_t total = size * nmemb;
    size_t done = 0;
    const unsigned char *src = (const unsigned char *)ptr;
    if (f->flags_ & _F_UNBUF)
    {
        while (done < total)
        {
            size_t chunk = total - done;
            if (chunk > 0x7FFF0000U)
                chunk = 0x7FFF0000U;
            int w = write(f->fd_, src + done, (int)chunk);
            if (w <= 0)
            {
                f->flags_ |= _F_ERR;
                break;
            }
            done += (size_t)w;
        }
        funlockfile(f);
        return done / size;
    }
    while (done < total)
    {
        size_t rem = total - done;
        if (rem >= sizeof(f->buf_))
        {
            if (f->buf_pos_ > 0 && flush_write_buf(f) == EOF)
                break;
            size_t chunk = (rem > 0x7FFF0000U) ? 0x7FFF0000U : rem;
            int w = write(f->fd_, src + done, (int)chunk);
            if (w <= 0)
            {
                f->flags_ |= _F_ERR;
                break;
            }
            done += (size_t)w;
            continue;
        }
        int space = (int)sizeof(f->buf_) - f->buf_pos_;
        if (space == 0)
        {
            if (flush_write_buf(f) == EOF)
                break;
            space = (int)sizeof(f->buf_);
        }
        size_t chunk = rem;
        if (chunk > (size_t)space)
            chunk = (size_t)space;
        memcpy(f->buf_ + f->buf_pos_, src + done, chunk);
        f->buf_pos_ += (int)chunk;
        done += chunk;
    }
    if (f == &__stdio_stdout && f->buf_pos_ > 0 && is_stdout_linebuf() &&
        memchr(src, '\n', total) != NULL)
    {
        if (flush_write_buf(f) == EOF)
        {
            funlockfile(f);
            return 0;
        }
    }
    funlockfile(f);
    return done / size;
}
int fseek(FILE *stream, long offset, int whence)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return -1;
    flockfile(f);
    if (f->last_op_ == _OP_WRITE)
    {
        if (flush_write_buf(f) == EOF)
        {
            funlockfile(f);
            return -1;
        }
    }
    else if (f->last_op_ == _OP_READ && whence == SEEK_CUR)
        offset -= (long)(f->buf_len_ - f->buf_pos_ + (f->ungetc_ch_ >= 0 ? 1 : 0));
    f->buf_pos_ = 0;
    f->buf_len_ = 0;
    f->ungetc_ch_ = -1;
    f->last_op_ = _OP_NONE;
    f->flags_ &= ~_F_EOF;
    int rc = (lseek(f->fd_, (long long)offset, whence) < 0) ? -1 : 0;
    funlockfile(f);
    return rc;
}
long ftell(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return -1L;
    flockfile(f);
    long long pos = lseek(f->fd_, 0, SEEK_CUR);
    if (pos < 0)
    {
        funlockfile(f);
        return -1L;
    }
    if (f->last_op_ == _OP_READ)
        pos -= (long long)(f->buf_len_ - f->buf_pos_ + (f->ungetc_ch_ >= 0 ? 1 : 0));
    else if (f->last_op_ == _OP_WRITE)
        pos += (long long)f->buf_pos_;
    funlockfile(f);
    return (long)pos;
}
void rewind(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return;
    flockfile(f);
    fseek(stream, 0L, SEEK_SET);
    f->flags_ &= ~(_F_ERR | _F_EOF);
    funlockfile(f);
}
int feof(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    flockfile(f);
    int r = (f->flags_ & _F_EOF) != 0;
    funlockfile(f);
    return r;
}
int ferror(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return 0;
    flockfile(f);
    int r = (f->flags_ & _F_ERR) != 0;
    funlockfile(f);
    return r;
}
void clearerr(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return;
    flockfile(f);
    f->flags_ &= ~(_F_EOF | _F_ERR);
    funlockfile(f);
}
int fileno(FILE *stream)
{
    struct _FILE *f = __stdio_resolve_file(stream);
    return f ? f->fd_ : -1;
}
void perror(const char *s)
{
    const char *err = strerror(errno);
    if (s && s[0])
        fprintf(stderr, "%s: %s\n", s, err);
    else
        fprintf(stderr, "%s\n", err);
}
int remove(const char *pathname)
{
    if (!pathname)
        return -1;
    if (unlink(pathname) == 0)
        return 0;
    return rmdir(pathname);
}
FILE *tmpfile(void)
{
    char tmpl[] = "/tmp/tmpf_XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0)
        return NULL;
    unlink(tmpl);
    FILE *fp = fdopen(fd, "w+");
    if (!fp)
        close(fd);
    return fp;
}
int setvbuf(FILE *stream, char *buf, int mode, size_t size)
{
    (void)buf;
    (void)size;
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f)
        return -1;
    flockfile(f);
    if (mode == _IONBF)
        f->flags_ |= _F_UNBUF;
    else
        f->flags_ &= ~_F_UNBUF;
    if (f == &__stdio_stdout)
        stdout_buf_mode__ = mode;
    funlockfile(f);
    return 0;
}
void setbuf(FILE *stream, char *buf)
{
    setvbuf(stream, buf, buf ? _IOFBF : _IONBF, BUFSIZ);
}
int fseeko(FILE *stream, off_t offset, int whence)
{
    return fseek(stream, (long)offset, whence);
}
off_t ftello(FILE *stream)
{
    return (off_t)ftell(stream);
}
int fgetpos(FILE *stream, fpos_t *pos)
{
    if (!pos)
    {
        errno = EINVAL;
        return -1;
    }
    off_t p = ftello(stream);
    if (p < 0)
        return -1;
    *pos = (fpos_t)p;
    return 0;
}
int fsetpos(FILE *stream, const fpos_t *pos)
{
    if (!pos)
    {
        errno = EINVAL;
        return -1;
    }
    return fseeko(stream, (off_t)(*pos), SEEK_SET);
}
char *tmpnam(char *s)
{
    static char buf__[L_tmpnam];
    static usize seq__ = 0;
    char *out = s ? s : buf__;
    snprintf(out, L_tmpnam, "/tmp/tn_%d_%lu", getpid(), (unsigned long)seq__++);
    return out;
}

// end