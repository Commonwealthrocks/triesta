// e820.h
// last updated: 14/12/2026
#pragma once
#include "types.h"
#define E820_USABLE 1
#define E820_RESERVED 2
#define E820_ACPI_RECLAIMABLE 3
#define E820_ACPI_NVS 4
#define E820_BAD_MEMORY 5
#define BOOT_EXT_MAGIC 0x54524945U
#define BOOT_EXT_VERSION 1U
#define BOOT_FB_FMT_BGRX 0U
#define BOOT_FB_FMT_RGBX 1U
#define BOOT_FB_FMT_BITMASK 2U
#define BOOT_E820_EXT_MAX 512U
struct e820_entry
{
    u64 base_addr_;
    u64 len_;
    u32 type_;
    u32 acpi_ext_;
} __attribute__((packed));
struct boot_ext_info
{
    u32 version_;
    u32 fb_fmt_;
    u32 fb_red_mask_;
    u32 fb_green_mask_;
    u32 fb_blue_mask_;
    u32 ext_e820_cnt_;
    u64 ext_e820_phys_;
    u64 fb_size_;
} __attribute__((packed));
// legacy e820 map at 0x0500, extended boot info at 0x0920
#define E820_COUNT_PTR ((u32 *)0x0500)
#define E820_ARRAY_PTR ((struct e820_entry *)0x0504)
#define BOOT_EXT_INFO_PTR ((volatile struct boot_ext_info *)0x0920)

// end