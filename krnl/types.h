// types.h
// last updated: 17/11/2026
#pragma once
#include <stdbool.h>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed char i8;
typedef signed short i16;
typedef signed int i32;
typedef signed long long i64;
typedef unsigned long long usize;
typedef signed long long isize;
// panic only on impossible kernel invariant bugs; never caller faults
void panic(const char *fmt, ...) __attribute__((noreturn));
#define kassert(cond)                                                       do                                                                      {                                                                       if (!(cond))                                                        panic("kassert failed: %s (%s:%d)", #cond, __FILE__, __LINE__); } while (0)

// end