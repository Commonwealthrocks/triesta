// acpi.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
#define MAX_CPUS 16
#define ACPI_MAX_IOAPICS 8
#define ACPI_MAX_MCFG 8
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
struct acpi_madt_lapic_ovr
{
    struct acpi_madt_rec hdr_;
    u16 rsv_;
    u64 lapic_addr_;
} __attribute__((packed));
struct acpi_madt_x2apic
{
    struct acpi_madt_rec hdr_;
    u16 rsv_;
    u32 x2apic_id_;
    u32 flags_;
    u32 acpi_uid_;
} __attribute__((packed));
struct acpi_mcfg_alloc
{
    u64 base_addr_;
    u16 seg_group_;
    u8 start_bus_;
    u8 end_bus_;
    u32 rsv_;
} __attribute__((packed));
struct acpi_ioapic_info
{
    u8 id_;
    u32 gsi_base_;
    u64 phys_addr_;
};
struct acpi_gas
{
    u8 addr_space_id_;
    u8 reg_bit_width_;
    u8 reg_bit_offset_;
    u8 access_size_;
    u64 addr_;
} __attribute__((packed));
struct acpi_hpet
{
    struct acpi_sdt_hdr hdr_;
    u32 event_timer_block_id_;
    struct acpi_gas base_addr_;
    u8 hpet_number_;
    u16 min_tick_;
    u8 page_prot_;
} __attribute__((packed));
struct acpi_fadt
{
    struct acpi_sdt_hdr hdr_;
    u32 firmware_ctrl_;
    u32 dsdt_addr_;
    u8 rsv0_;
    u8 preferred_pm_profile_;
    u16 sci_int_;
    u32 smi_cmd_;
    u8 acpi_enable_;
    u8 acpi_disable_;
    u8 s4bios_req_;
    u8 pstate_cnt_;
    u32 pm1a_evt_blk_;
    u32 pm1b_evt_blk_;
    u32 pm1a_cnt_blk_;
    u32 pm1b_cnt_blk_;
    u32 pm2_cnt_blk_;
    u32 pm_tmr_blk_;
    u32 gpe0_blk_;
    u32 gpe1_blk_;
    u8 pm1_evt_len_;
    u8 pm1_cnt_len_;
    u8 pm2_cnt_len_;
    u8 pm_tmr_len_;
    u8 gpe0_blk_len_;
    u8 gpe1_blk_len_;
    u8 gpe1_base_;
    u8 cst_cnt_;
    u16 p_lvl2_lat_;
    u16 p_lvl3_lat_;
    u16 flush_size_;
    u16 flush_stride_;
    u8 duty_offset_;
    u8 duty_width_;
    u8 day_alrm_;
    u8 mon_alrm_;
    u8 century_;
    u16 iapc_boot_arch_;
    u8 rsv1_;
    u32 flags_;
    struct acpi_gas reset_reg_;
    u8 reset_value_;
    u16 arm_boot_arch_;
    u8 fadt_minor_ver_;
    u64 x_firmware_ctrl_;
    u64 x_dsdt_addr_;
    struct acpi_gas x_pm1a_evt_blk_;
    struct acpi_gas x_pm1b_evt_blk_;
    struct acpi_gas x_pm1a_cnt_blk_;
    struct acpi_gas x_pm1b_cnt_blk_;
    struct acpi_gas x_pm2_cnt_blk_;
    struct acpi_gas x_pm_tmr_blk_;
} __attribute__((packed));
struct smp_cpu_info
{
    u32 acpi_id_;
    u32 apic_id_;
    u32 flags_;
    i32 is_bsp_;
    i32 is_online_;
};
int acpi__init(void);
int acpi__fetch_cpu_cnt(void);
struct smp_cpu_info *acpi__fetch_cpu(int idx);
u64 acpi__fetch_rsdp_phys(void);
u64 acpi__fetch_lapic_addr(void);
u64 acpi__fetch_ioapic_addr(void);
int acpi__fetch_ioapic_cnt(void);
const struct acpi_ioapic_info *acpi__fetch_ioapic(int idx);
int acpi__fetch_mcfg_cnt(void);
const struct acpi_mcfg_alloc *acpi__fetch_mcfg(int idx);
u64 acpi__fetch_hpet_addr(void);
bool acpi__fetch_pm_tmr(u16 *out_port, bool *out_is_32bit);
u64 acpi__fetch_vmgenid_phys(void);
bool acpi__shutdown(void);
bool acpi__reboot(void);
u32 acpi__map_isa_irq(u8 isa_irq);
u32 acpi__map_isa_irq_flags(u8 isa_irq, u16 *out_flags);

// end