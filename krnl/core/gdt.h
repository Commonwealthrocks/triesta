// gdt.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
struct gdt_entry_bits
{
    u32 limit_low_ : 16;
    u32 base_low_ : 24;
    u32 accessed_ : 1;
    u32 rw_ : 1;
    u32 conforming_expand_ : 1;
    u32 code_ : 1;
    u32 is_code_data_ : 1;
    u32 dpl_ : 2;
    u32 present_ : 1;
    u32 limit_high_ : 4;
    u32 avail_ : 1;
    u32 long_mode_ : 1;
    u32 big_ : 1;
    u32 gran_ : 1;
    u32 base_high_ : 8;
} __attribute__((packed));
struct tss_entry
{
    u32 rsv0_;
    u64 rsp0_;
    u64 rsp1_;
    u64 rsp2_;
    u64 rsv1_;
    u64 ist1_;
    u64 ist2_;
    u64 ist3_;
    u64 ist4_;
    u64 ist5_;
    u64 ist6_;
    u64 ist7_;
    u64 rsv2_;
    u16 rsv3_;
    u16 iopb_off_;
} __attribute__((packed));
void gdt__init(void);
void tss__set_rsp0(u64 rsp0);

// end