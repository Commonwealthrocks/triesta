// serial.h
// last updated: 14/12/2026
#pragma once
#include "types.h"
#include "core/io.h"
#include "core/lock.h"
#include "arch/smp.h"
extern smp_spinlock_t serial_lock__;
extern bool has_serial_uart__;
static inline void serial__init(void)
{
    has_serial_uart__ = false;
    outb(0x3F8 + 7, 0x5A);
    if (inb(0x3F8 + 7) != 0x5A)
        return;
    outb(0x3F8 + 7, 0xA5);
    if (inb(0x3F8 + 7) != 0xA5)
        return;
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x01);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x1E);
    outb(0x3F8 + 0, 0xAE);
    int spins = 10000;
    while (((inb(0x3F8 + 5) & 1U) == 0) && --spins > 0)
        __asm__ __volatile__("pause");
    if (spins <= 0 || inb(0x3F8 + 0) != 0xAE)
        return;
    outb(0x3F8 + 4, 0x0B);
    for (int i = 0; i < 16 && (inb(0x3F8 + 5) & 1U) != 0; i++)
        (void)inb(0x3F8 + 0);
    has_serial_uart__ = true;
}
static inline bool has_serial_rx(void)
{
    if (!has_serial_uart__)
        return false;
    u8 lsr = inb(0x3F8 + 5);
    if (lsr == 0xFFU)
        return false;
    return (lsr & 1U) != 0;
}
static inline char serial__read_byte(void)
{
    if (!has_serial_uart__)
        return 0;
    return (char)inb(0x3F8);
}
// locked ->
static inline void serial__wait_thre_unlocked__(void)
{
    if (!has_serial_uart__)
        return;
    int timeout = 200000;
    while (--timeout > 0)
    {
        u8 lsr = inb(0x3F8 + 5);
        if (lsr == 0xFFU || (lsr & 0x20U) != 0)
            break;
        __asm__ __volatile__("pause");
    }
}
// locked ->
static inline void serial__putc_unlocked__(char c)
{
    if (!has_serial_uart__)
        return;
    serial__wait_thre_unlocked__();
    outb(0x3F8, (u8)c);
}
static inline void serial__putc(char c)
{
    if (!has_serial_uart__)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&serial_lock__, &flags);
    serial__putc_unlocked__(c);
    spin_unlock_irqrestore(&serial_lock__, flags);
}
// locked ->
static inline void serial__puts_unlocked__(const char *s)
{
    if (!s || !has_serial_uart__)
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
    if (!s || !has_serial_uart__)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&serial_lock__, &flags);
    serial__puts_unlocked__(s);
    spin_unlock_irqrestore(&serial_lock__, flags);
}
static inline void serial__put_hex(u64 val)
{
    if (!has_serial_uart__)
        return;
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
    if (!has_serial_uart__)
        return;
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