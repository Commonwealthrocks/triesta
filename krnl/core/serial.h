// serial.h
// last updated: 30/11/2026
#pragma once
#include "types.h"
#include "core/io.h"
#include "core/lock.h"
#include "arch/smp.h"
extern smp_spinlock_t serial_lock__;
static inline void serial__init(void)
{
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x01);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x0B);
}
static inline bool has_serial_rx(void)
{
    return (inb(0x3F8 + 5) & 1) != 0;
}
static inline char serial__read_byte(void)
{
    return (char)inb(0x3F8);
}
// locked ->
static inline void serial__wait_thre_unlocked__(void)
{
    int timeout = 2000000;
    while (((inb(0x3F8 + 5) & 0x20) == 0) && --timeout > 0)
        __asm__ __volatile__("pause");
}
// locked ->
static inline void serial__putc_unlocked__(char c)
{
    serial__wait_thre_unlocked__();
    outb(0x3F8, (u8)c);
}
static inline void serial__putc(char c)
{
    irq_flags_t flags;
    spin_lock_irqsave(&serial_lock__, &flags);
    serial__putc_unlocked__(c);
    spin_unlock_irqrestore(&serial_lock__, flags);
}
// locked ->
static inline void serial__puts_unlocked__(const char *s)
{
    if (!s)
        return;
    char prev = 0;
    while (*s)
    {
        serial__wait_thre_unlocked__();
        int burst = 0;
        while (*s && burst < 16)
        {
            if (*s == '\n' && prev != '\r')
            {
                outb(0x3F8, '\r');
                burst++;
                if (burst >= 16)
                {
                    prev = '\r';
                    break;
                }
            }
            prev = *s;
            outb(0x3F8, (u8)(*s++));
            burst++;
        }
    }
}
static inline void serial__puts(const char *s)
{
    if (!s)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&serial_lock__, &flags);
    serial__puts_unlocked__(s);
    spin_unlock_irqrestore(&serial_lock__, flags);
}
static inline void serial__put_hex(u64 val)
{
    const char hex[] = "0123456789ABCDEF";
    irq_flags_t flags;
    spin_lock_irqsave(&serial_lock__, &flags);
    serial__puts_unlocked__("0x");
    bool is_started = false;
    for (int i = 60; i >= 0; i -= 4)
    {
        int nibble = (int)((val >> i) & 0xF);
        if (nibble != 0 || i == 0 || is_started)
        {
            is_started = true;
            serial__putc_unlocked__(hex[nibble]);
        }
    }
    spin_unlock_irqrestore(&serial_lock__, flags);
}
static inline void serial__put_dec(u64 val)
{
    if (val == 0)
    {
        serial__putc('0');
        return;
    }
    char buf[32];
    int idx = 0;
    while (val > 0)
    {
        buf[idx++] = (char)('0' + (val % 10));
        val /= 10;
    }
    irq_flags_t flags;
    spin_lock_irqsave(&serial_lock__, &flags);
    for (int i = idx - 1; i >= 0; i--)
        serial__putc_unlocked__(buf[i]);
    spin_unlock_irqrestore(&serial_lock__, flags);
}

// end