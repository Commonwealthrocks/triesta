// e820.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#define E820_USABLE 1
#define E820_RESERVED 2
#define E820_ACPI_RECLAIMABLE 3
#define E820_ACPI_NVS 4
#define E820_BAD_MEMORY 5
struct e820_entry
{
    u64 base_addr_;
    u64 len_;
    u32 type_;
    u32 acpi_ext_;
} __attribute__((packed));
// bootloader stages the memory map at 0x0500
#define E820_COUNT_PTR ((u32 *)0x0500)
#define E820_ARRAY_PTR ((struct e820_entry *)0x0504)

// end