// acpi.c
// last updated: 19/11/2026
#include "acpi.h"
#include "apic.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "mm/vmm.h"
static struct acpi_rsdp *rsdp__ = 0;
static struct acpi_madt *madt__ = 0;
static struct smp_cpu_info smp_cpus__[MAX_CPUS];
static i32 smp_cpu_cnt__ = 0;
static u64 lapic_phys_base__ = LAPIC_DEFAULT_BASE;
static u64 ioapic_phys_base__ = 0;
static u64 vmgenid_phys_base__ = 0;
static bool is_checksum_ok(const u8 *ptr, int len)
{
    u8 sum = 0;
    for (int i = 0; i < len; i++)
        sum += ptr[i];
    return sum == 0;
}
static struct acpi_rsdp *grp_rsdp_range(u64 start, u64 end)
{
    for (u64 addr = start; addr < end; addr += 16)
    {
        if (memcmp((const void *)addr, "RSD PTR ", 8) == 0)
        {
            struct acpi_rsdp *cand = (struct acpi_rsdp *)addr;
            if (is_checksum_ok((const u8 *)cand, 20))
                return cand;
        }
    }
    return 0;
}
static struct acpi_rsdp *grp_rsdp(void)
{
    if (*(const volatile u32 *)0x090C == 0x54524945U)
    {
        u64 uefi_rsdp = *(const volatile u64 *)0x0910;
        if (uefi_rsdp != 0 && uefi_rsdp < 0x100000000ULL &&
            memcmp((const void *)uefi_rsdp, "RSD PTR ", 8) == 0 &&
            is_checksum_ok((const u8 *)uefi_rsdp, 20))
            return (struct acpi_rsdp *)uefi_rsdp;
    }
    u16 ebda_seg = *(const u16 *)0x040E;
    if (ebda_seg)
    {
        u64 ebda_addr = (u64)ebda_seg << 4;
        if (ebda_addr >= 0x80000 && ebda_addr < 0xA0000)
        {
            struct acpi_rsdp *p = grp_rsdp_range(ebda_addr, ebda_addr + 1024);
            if (p)
                return p;
        }
    }
    return grp_rsdp_range(0x000E0000ULL, 0x00100000ULL);
}
int acpi__init(void)
{
    serial__puts("kernel: ACPI: scanning for RSDP...\n");
    rsdp__ = grp_rsdp();
    if (!rsdp__)
    {
        serial__puts("kernel: ACPI: RSDP not found, using single-core LAPIC\n");
        smp_cpu_cnt__ = 1;
        smp_cpus__[0].acpi_id_ = 0;
        smp_cpus__[0].apic_id_ = 0;
        smp_cpus__[0].flags_ = 1;
        smp_cpus__[0].is_bsp_ = 1;
        smp_cpus__[0].is_online_ = 1;
        return 0;
    }
    char oem[7];
    memcpy(oem, rsdp__->oem_id_, 6);
    oem[6] = '\0';
    serial__puts("kernel: ACPI: found RSDP (OEM: ");
    serial__puts(oem);
    serial__puts(", Rev: ");
    serial__putc('0' + rsdp__->rev_);
    serial__puts(")\n");
    if (rsdp__->rev_ >= 2 && rsdp__->xsdt_addr_ != 0 && rsdp__->xsdt_addr_ < 0x100000000ULL)
    {
        struct acpi_sdt_hdr *xsdt = (struct acpi_sdt_hdr *)rsdp__->xsdt_addr_;
        if (memcmp(xsdt->sig_, "XSDT", 4) == 0 &&
            is_checksum_ok((const u8 *)xsdt, (int)xsdt->len_))
        {
            int x_cnt = (int)((xsdt->len_ - sizeof(struct acpi_sdt_hdr)) / 8);
            const u64 *x_ents = (const u64 *)((u64)xsdt + sizeof(struct acpi_sdt_hdr));
            for (int i = 0; i < x_cnt; i++)
            {
                if (x_ents[i] == 0 || x_ents[i] >= 0x100000000ULL)
                    continue;
                struct acpi_sdt_hdr *hdr = (struct acpi_sdt_hdr *)x_ents[i];
                if (memcmp(hdr->sig_, "APIC", 4) == 0 && is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
                    madt__ = (struct acpi_madt *)hdr;
                else if (memcmp(hdr->sig_, "VGIA", 4) == 0 &&
                         hdr->len_ >= sizeof(struct acpi_sdt_hdr) + 8 &&
                         is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
                    vmgenid_phys_base__ = *(const u64 *)((const u8 *)hdr + sizeof(struct acpi_sdt_hdr));
            }
        }
    }
    if (!madt__ && rsdp__->rsdt_addr_ != 0)
    {
        struct acpi_sdt_hdr *rsdt = (struct acpi_sdt_hdr *)((u64)rsdp__->rsdt_addr_);
        if (!rsdt || memcmp(rsdt->sig_, "RSDT", 4) != 0 ||
            !is_checksum_ok((const u8 *)rsdt, (int)rsdt->len_))
        {
            serial__puts("kernel: ACPI: invalid RSDT table.\n");
            return 0;
        }
        int entry_cnt = (int)((rsdt->len_ - sizeof(struct acpi_sdt_hdr)) / 4);
        const u32 *entries = (const u32 *)((u64)rsdt + sizeof(struct acpi_sdt_hdr));
        for (int i = 0; i < entry_cnt; i++)
        {
            struct acpi_sdt_hdr *hdr = (struct acpi_sdt_hdr *)((u64)entries[i]);
            if (!hdr)
                continue;
            if (memcmp(hdr->sig_, "APIC", 4) == 0 && is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
                madt__ = (struct acpi_madt *)hdr;
            else if (memcmp(hdr->sig_, "VGIA", 4) == 0 &&
                     hdr->len_ >= sizeof(struct acpi_sdt_hdr) + 8 &&
                     is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
            {
                vmgenid_phys_base__ = *(const u64 *)((const u8 *)hdr + sizeof(struct acpi_sdt_hdr));
            }
        }
    }
    if (!madt__)
    {
        serial__puts("kernel: ACPI: MADT (APIC table) not found\n");
        smp_cpu_cnt__ = 1;
        smp_cpus__[0].acpi_id_ = 0;
        smp_cpus__[0].apic_id_ = 0;
        smp_cpus__[0].flags_ = 1;
        smp_cpus__[0].is_bsp_ = 1;
        smp_cpus__[0].is_online_ = 1;
        return 0;
    }
    lapic_phys_base__ = madt__->lapic_addr_;
    u32 bsp_apic_id = 0;
    if (is_apic_enabled())
        bsp_apic_id = (lapic__fetch(LAPIC_ID) >> 24) & 0xFF;
    smp_cpu_cnt__ = 0;
    const u8 *p = (const u8 *)madt__ + sizeof(struct acpi_madt);
    const u8 *end = (const u8 *)madt__ + madt__->hdr_.len_;
    while (p < end)
    {
        const struct acpi_madt_rec *rec = (const struct acpi_madt_rec *)p;
        if (rec->len_ < sizeof(struct acpi_madt_rec))
            break;
        if (rec->type_ == 0)
        {
            const struct acpi_madt_lapic *lapic_rec = (const struct acpi_madt_lapic *)rec;
            if ((lapic_rec->flags_ & 1) || (lapic_rec->flags_ & 2))
            {
                if (smp_cpu_cnt__ < MAX_CPUS)
                {
                    smp_cpus__[smp_cpu_cnt__].acpi_id_ = lapic_rec->acpi_id_;
                    smp_cpus__[smp_cpu_cnt__].apic_id_ = lapic_rec->apic_id_;
                    smp_cpus__[smp_cpu_cnt__].flags_ = lapic_rec->flags_;
                    smp_cpus__[smp_cpu_cnt__].is_bsp_ = (lapic_rec->apic_id_ == bsp_apic_id);
                    smp_cpus__[smp_cpu_cnt__].is_online_ = smp_cpus__[smp_cpu_cnt__].is_bsp_;
                    smp_cpu_cnt__++;
                }
            }
        }
        else if (rec->type_ == 1)
        {
            const struct acpi_madt_ioapic *io_rec = (const struct acpi_madt_ioapic *)rec;
            ioapic_phys_base__ = io_rec->ioapic_addr_;
        }
        p += rec->len_;
    }
    serial__puts("kernel: ACPI: MADT parsed; discovered ");
    serial__putc('0' + (smp_cpu_cnt__ % 10));
    serial__puts(" CPU core(s).\n");
    return smp_cpu_cnt__;
}
int acpi__fetch_cpu_cnt(void)
{
    return smp_cpu_cnt__ > 0 ? smp_cpu_cnt__ : 1;
}
struct smp_cpu_info *acpi__fetch_cpu(int idx)
{
    if (idx < 0 || idx >= smp_cpu_cnt__)
        return 0;
    return &smp_cpus__[idx];
}
u64 acpi__fetch_lapic_addr(void)
{
    return lapic_phys_base__;
}
u64 acpi__fetch_ioapic_addr(void)
{
    return ioapic_phys_base__;
}
u64 acpi__fetch_vmgenid_phys(void)
{
    return vmgenid_phys_base__;
}

// end