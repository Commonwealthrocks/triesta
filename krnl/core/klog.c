// klog.c
// last updated: 16/12/2026
#include "klog.h"
#include "core/lock.h"
#include "mm/heap.h"
#define KLOG_CAP 32768U
extern smp_spinlock_t serial_lock__;
static char klog_buf__[KLOG_CAP];
static u32 klog_head__ = 0;
static u32 klog_len__ = 0;
void klog__putc_unlocked(char c)
{
    if (c == '\0' || c == '\r')
        return;
    klog_buf__[klog_head__] = c;
    klog_head__ = (klog_head__ + 1U) % KLOG_CAP;
    if (klog_len__ < KLOG_CAP)
        klog_len__++;
}
void klog__puts_unlocked(const char *s)
{
    if (!s)
        return;
    while (*s)
        klog__putc_unlocked(*s++);
}
u32 klog__len(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&serial_lock__, &flags);
    u32 n = klog_len__;
    spin_unlock_irqrestore(&serial_lock__, flags);
    return n;
}
char *klog__snapshot(u32 *out_len)
{
    if (!out_len)
        return 0;
    *out_len = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&serial_lock__, &flags);
    u32 n = klog_len__;
    u32 head = klog_head__;
    spin_unlock_irqrestore(&serial_lock__, flags);
    char *out = (char *)malloc_kern((usize)n + 1U);
    if (!out)
        return 0;
    spin_lock_irqsave(&serial_lock__, &flags);
    u32 cur_n = klog_len__;
    if (cur_n > n)
        cur_n = n;
    head = klog_head__;
    u32 start = (head + KLOG_CAP - cur_n) % KLOG_CAP;
    for (u32 i = 0; i < cur_n; i++)
        out[i] = klog_buf__[(start + i) % KLOG_CAP];
    out[cur_n] = '\0';
    spin_unlock_irqrestore(&serial_lock__, flags);
    *out_len = cur_n;
    return out;
}

// end