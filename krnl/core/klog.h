// klog.h
// last updated: 16/12/2026
#pragma once
#include "types.h"
void klog__putc_unlocked(char c);
void klog__puts_unlocked(const char *s);
char *klog__snapshot(u32 *out_len);
u32 klog__len(void);

// end