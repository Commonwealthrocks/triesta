// acpi.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#define MAX_CPUS 16
struct acpi_rsdp
{
    char sig_[8];
    u8 cksum_;
    char oem_id_[6];
    u8 rev_;
    u32 rsdt_addr_;
    u32 len_;
    u64 xsdt_addr_;
    u8 ext_cksum_;
    u8 rsv_[3];
} __attribute__((packed));
struct acpi_sdt_hdr
{
    char sig_[4];
    u32 len_;
    u8 rev_;
    u8 cksum_;
    char oem_id_[6];
    char oem_tbl_id_[8];
    u32 oem_rev_;
    u32 creator_id_;
    u32 creator_rev_;
} __attribute__((packed));
struct acpi_madt
{
    struct acpi_sdt_hdr hdr_;
    u32 lapic_addr_;
    u32 flags_;
} __attribute__((packed));
struct acpi_madt_rec
{
    u8 type_;
    u8 len_;
} __attribute__((packed));
struct acpi_madt_lapic
{
    struct acpi_madt_rec hdr_;
    u8 acpi_id_;
    u8 apic_id_;
    u32 flags_;
} __attribute__((packed));
struct acpi_madt_ioapic
{
    struct acpi_madt_rec hdr_;
    u8 ioapic_id_;
    u8 rsv_;
    u32 ioapic_addr_;
    u32 gsi_base_;
} __attribute__((packed));
struct acpi_madt_iso
{
    struct acpi_madt_rec hdr_;
    u8 bus_;
    u8 src_;
    u32 gsi_;
    u16 flags_;
} __attribute__((packed));
struct smp_cpu_info
{
    u8 acpi_id_;
    u8 apic_id_;
    u32 flags_;
    i32 is_bsp_;
    i32 is_online_;
};
int acpi__init(void);
int acpi__fetch_cpu_cnt(void);
struct smp_cpu_info *acpi__fetch_cpu(int idx);
u64 acpi__fetch_lapic_addr(void);
u64 acpi__fetch_ioapic_addr(void);
u64 acpi__fetch_vmgenid_phys(void);

// end