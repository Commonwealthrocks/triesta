// stdio_internal.h
// last updated: 26/12/2026
#pragma once
#include <stdio.h>
#include <triesta_types.h>
#define _F_READ 0x01
#define _F_WRITE 0x02
#define _F_EOF 0x04
#define _F_ERR 0x08
#define _F_STATIC 0x10
#define _F_UNBUF 0x20
#define _OP_NONE 0
#define _OP_READ 1
#define _OP_WRITE 2
struct _FILE
{
    int fd_;
    int flags_;
    int ungetc_ch_;
    int buf_pos_;
    int buf_len_;
    int last_op_;
    volatile int lock_state_;
    int lock_depth_;
    unsigned long lock_owner_;
    int refcount_;
    u8 buf_[BUFSIZ];
};
struct _FILE *__stdio_resolve_file(FILE *stream);
int __stdio_flush_write_locked(struct _FILE *f);
void __stdio_flush_exit(void);
extern struct _FILE __stdio_stdin;
extern struct _FILE __stdio_stdout;

// end