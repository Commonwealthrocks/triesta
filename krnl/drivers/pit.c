// pit.c
// last updated: 17/11/2026
#include "pit.h"
#include "core/io.h"
void pit__init(u32 freq)
{
    // PIT oscillator runs at 1.193182 MHz
    u32 divisor = 1193180 / freq;
    outb(0x43, 0x36);
    outb(0x40, (u8)(divisor & 0xFF));
    outb(0x40, (u8)((divisor >> 8) & 0xFF));
}
u64 pit__calib_wait_ms(u32 ms)
{
    if (ms == 0 || ms > 50)
        ms = 10;
    u32 ticks = (u32)(((u64)ms * 1193182ULL + 500ULL) / 1000ULL);
    if (ticks > 0xFFFFU)
        ticks = 0xFFFFU;
    // mute speaker (bit 1 = 0) and enable PIT Ch2 gate (bit 0 = 1)
    u8 orig_61 = inb(0x61);
    outb(0x61, (u8)((orig_61 & ~0x02) | 0x01));
    outb(0x43, 0xB0);
    outb(0x42, (u8)(ticks & 0xFFU));
    outb(0x42, (u8)((ticks >> 8) & 0xFFU));
    u32 timeout = 100000000U;
    while (((inb(0x61) & 0x20) == 0) && timeout > 0)
    {
        timeout--;
        __asm__ __volatile__("pause");
    }
    outb(0x61, (u8)(orig_61 & ~0x01));
    if (timeout == 0)
        return 0;
    return ((u64)ticks * 1000000ULL) / 1193182ULL;
}

// end