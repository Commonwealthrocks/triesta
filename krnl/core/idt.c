// idt.c
// last updated: 19/11/2026
#include "types.h"
#include "core/io.h"
struct idt_entry
{
    u16 isr_low_;
    u16 kern_cs_;
    u8 ist_;
    u8 attr_;
    u16 isr_mid_;
    u32 isr_high_;
    u32 rsv_;
} __attribute__((packed));
struct idt_ptr
{
    u16 limit_;
    u64 base_;
} __attribute__((packed));
static struct idt_entry idt__[256];
struct idt_ptr idtp__;
extern void isr33(void);
void idt__set_gate_ist(int num, u64 base, u8 ist)
{
    idt__[num].isr_low_ = (u16)(base & 0xFFFF);
    idt__[num].kern_cs_ = 0x08;
    idt__[num].ist_ = ist & 0x7;
    idt__[num].attr_ = 0x8E;
    idt__[num].isr_mid_ = (u16)((base >> 16) & 0xFFFF);
    idt__[num].isr_high_ = (u32)((base >> 32) & 0xFFFFFFFFU);
    idt__[num].rsv_ = 0;
}
void idt__set_gate(int num, u64 base)
{
    idt__set_gate_ist(num, base, 0);
}
void idt__init(void)
{
    idtp__.limit_ = (sizeof(struct idt_entry) * 256) - 1;
    idtp__.base_ = (u64)&idt__;
    for (int i = 0; i < 256; i++)
    {
        idt__[i].isr_low_ = 0;
        idt__[i].kern_cs_ = 0;
        idt__[i].ist_ = 0;
        idt__[i].attr_ = 0;
        idt__[i].isr_mid_ = 0;
        idt__[i].isr_high_ = 0;
        idt__[i].rsv_ = 0;
    }
    outb(0x20, 0x11);
    outb(0xA0, 0x11);
    outb(0x21, 0x20);
    outb(0xA1, 0x28);
    outb(0x21, 0x04);
    outb(0xA1, 0x02);
    outb(0x21, 0x01);
    outb(0xA1, 0x01);
    outb(0x21, 0xFD);
    outb(0xA1, 0xFF);
    extern void isr0(void);
    extern void isr1(void);
    extern void isr2(void);
    extern void isr3(void);
    extern void isr4(void);
    extern void isr5(void);
    extern void isr6(void);
    extern void isr7(void);
    extern void isr8(void);
    extern void isr9(void);
    extern void isr10(void);
    extern void isr11(void);
    extern void isr12(void);
    extern void isr13(void);
    extern void isr14(void);
    extern void isr15(void);
    extern void isr16(void);
    extern void isr17(void);
    extern void isr18(void);
    extern void isr19(void);
    extern void isr20(void);
    extern void isr21(void);
    extern void isr22(void);
    extern void isr23(void);
    extern void isr24(void);
    extern void isr25(void);
    extern void isr26(void);
    extern void isr27(void);
    extern void isr28(void);
    extern void isr29(void);
    extern void isr30(void);
    extern void isr31(void);
    // i realize in OS-dev half of the code i write
    // is boilerplate slop and i don't know who thinks of
    // this nor who finds this fun; maybe i do...
    idt__set_gate(0, (u64)isr0);
    idt__set_gate_ist(1, (u64)isr1, 3);
    idt__set_gate_ist(2, (u64)isr2, 2);
    idt__set_gate(3, (u64)isr3);
    idt__set_gate(4, (u64)isr4);
    idt__set_gate(5, (u64)isr5);
    idt__set_gate(6, (u64)isr6);
    idt__set_gate(7, (u64)isr7);
    idt__set_gate_ist(8, (u64)isr8, 1);
    idt__set_gate(9, (u64)isr9);
    idt__set_gate(10, (u64)isr10);
    idt__set_gate(11, (u64)isr11);
    idt__set_gate(12, (u64)isr12);
    idt__set_gate(13, (u64)isr13);
    idt__set_gate(14, (u64)isr14);
    idt__set_gate(15, (u64)isr15);
    idt__set_gate(16, (u64)isr16);
    idt__set_gate(17, (u64)isr17);
    idt__set_gate(18, (u64)isr18);
    idt__set_gate(19, (u64)isr19);
    idt__set_gate(20, (u64)isr20);
    idt__set_gate(21, (u64)isr21);
    idt__set_gate(22, (u64)isr22);
    idt__set_gate(23, (u64)isr23);
    idt__set_gate(24, (u64)isr24);
    idt__set_gate(25, (u64)isr25);
    idt__set_gate(26, (u64)isr26);
    idt__set_gate(27, (u64)isr27);
    idt__set_gate(28, (u64)isr28);
    idt__set_gate(29, (u64)isr29);
    idt__set_gate(30, (u64)isr30);
    idt__set_gate(31, (u64)isr31);
    extern void isr32(void);
    idt__set_gate(32, (u64)isr32);
    idt__set_gate(33, (u64)isr33);
    extern void isr36(void);
    idt__set_gate(36, (u64)isr36);
    extern void isr_spurious(void);
    idt__set_gate(44, (u64)isr_spurious);
    extern void isr253(void);
    idt__set_gate(253, (u64)isr253);
    extern void isr254(void);
    idt__set_gate(254, (u64)isr254);
    idt__set_gate(39, (u64)isr_spurious);
    idt__set_gate(47, (u64)isr_spurious);
    extern void isr48(void);
    extern void isr49(void);
    extern void isr50(void);
    extern void isr51(void);
    extern void isr52(void);
    extern void isr53(void);
    extern void isr54(void);
    extern void isr55(void);
    extern void isr56(void);
    extern void isr57(void);
    extern void isr58(void);
    extern void isr59(void);
    extern void isr60(void);
    extern void isr61(void);
    extern void isr62(void);
    extern void isr63(void);
    extern void isr64(void);
    extern void isr65(void);
    extern void isr66(void);
    extern void isr67(void);
    extern void isr68(void);
    extern void isr69(void);
    extern void isr70(void);
    extern void isr71(void);
    void (*const vec_stubs[24])(void) = {
        isr48, isr49, isr50, isr51, isr52, isr53, isr54, isr55,
        isr56, isr57, isr58, isr59, isr60, isr61, isr62, isr63,
        isr64, isr65, isr66, isr67, isr68, isr69, isr70, isr71};
    for (int v = 0; v < 24; v++)
        idt__set_gate(48 + v, (u64)vec_stubs[v]);
    idt__set_gate(255, (u64)isr_spurious);
    // unmask IRQ2 cascade for slave PIC
    outb(0x21, inb(0x21) & ~(1 << 2));
    __asm__ __volatile__("lidt %0" : : "m"(idtp__));
}

// end