// serial.h
// last updated: 28/11/2026
#pragma once
#include "types.h"
static inline void serial__puts(const char *s)
{
    (void)s;
}
static inline void serial__putc(char c)
{
    (void)c;
}
static inline void serial__put_hex(u64 val)
{
    (void)val;
}
static inline void serial__put_dec(u64 val)
{
    (void)val;
}

// end