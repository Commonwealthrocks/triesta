// acpi.c
// last updated: 15/12/2026
#include "acpi.h"
#include "apic.h"
#include "uacpi_bridge.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "mm/vmm.h"
static const struct acpi_rsdp *rsdp__ = 0;
static u64 rsdp_phys__ = 0;
static const struct acpi_madt *madt__ = 0;
static struct smp_cpu_info smp_cpus__[MAX_CPUS];
static i32 smp_cpu_cnt__ = 0;
static u64 lapic_phys_base__ = LAPIC_DEFAULT_BASE;
static u64 ioapic_phys_base__ = 0;
static struct acpi_ioapic_info ioapics__[ACPI_MAX_IOAPICS];
static int ioapic_cnt__ = 0;
static struct acpi_mcfg_alloc mcfg_list__[ACPI_MAX_MCFG];
static int mcfg_cnt__ = 0;
static u64 hpet_phys_base__ = 0;
static u16 acpi_pm_tmr_port__ = 0;
static bool is_pm_tmr_32__ = false;
static u64 vmgenid_phys_base__ = 0;
static void acpi_parse_fadt(const struct acpi_fadt *fadt);
static bool is_checksum_ok(const u8 *ptr, int len)
{
    u8 sum = 0;
    for (int i = 0; i < len; i++)
        sum += ptr[i];
    return sum == 0;
}
static const void *acpi_map_phys(u64 phys, u64 size)
{
    if (phys == 0 || size == 0)
        return 0;
    if (phys < 0x100000000ULL && (phys + size) > phys && (phys + size) <= 0x100000000ULL)
        return (const void *)phys;
    return vmm__map_mmio(phys, size);
}
static const struct acpi_sdt_hdr *acpi_map_table(u64 phys)
{
    const struct acpi_sdt_hdr *hdr = (const struct acpi_sdt_hdr *)acpi_map_phys(phys, sizeof(struct acpi_sdt_hdr));
    if (!hdr || hdr->len_ < sizeof(struct acpi_sdt_hdr) || hdr->len_ > 0x400000U)
        return 0;
    if (phys >= 0x100000000ULL || (phys + hdr->len_) > 0x100000000ULL)
    {
        hdr = (const struct acpi_sdt_hdr *)vmm__map_mmio(phys, (u64)hdr->len_);
        if (!hdr)
            return 0;
    }
    return hdr;
}
static void acpi_parse_hpet(const struct acpi_sdt_hdr *hdr)
{
    if (!hdr || hdr->len_ < sizeof(struct acpi_hpet))
        return;
    if (!is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
        return;
    const struct acpi_hpet *hp = (const struct acpi_hpet *)hdr;
    if (hp->base_addr_.addr_space_id_ == 0 && hp->base_addr_.addr_ != 0)
        hpet_phys_base__ = hp->base_addr_.addr_;
}
static void acpi_parse_mcfg(const struct acpi_sdt_hdr *hdr)
{
    if (!hdr || hdr->len_ < sizeof(struct acpi_sdt_hdr) + 8U)
        return;
    if (!is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
        return;
    u32 body = hdr->len_ - (u32)sizeof(struct acpi_sdt_hdr) - 8U;
    u32 cnt = body / (u32)sizeof(struct acpi_mcfg_alloc);
    const struct acpi_mcfg_alloc *ents = (const struct acpi_mcfg_alloc *)((const u8 *)hdr + sizeof(struct acpi_sdt_hdr) + 8U);
    for (u32 i = 0; i < cnt && mcfg_cnt__ < ACPI_MAX_MCFG; i++)
    {
        if (ents[i].base_addr_ != 0 && ents[i].end_bus_ >= ents[i].start_bus_)
            mcfg_list__[mcfg_cnt__++] = ents[i];
    }
}
static bool has_cpu_apic_id(u32 apic_id)
{
    for (i32 i = 0; i < smp_cpu_cnt__; i++)
    {
        if (smp_cpus__[i].apic_id_ == apic_id)
            return true;
    }
    return false;
}
static const struct acpi_rsdp *grp_rsdp_range(u64 start, u64 end)
{
    for (u64 addr = start; addr < end; addr += 16)
    {
        if (memcmp((const void *)addr, "RSD PTR ", 8) == 0)
        {
            const struct acpi_rsdp *cand = (const struct acpi_rsdp *)addr;
            if (is_checksum_ok((const u8 *)cand, 20))
            {
                rsdp_phys__ = addr;
                return cand;
            }
        }
    }
    return 0;
}
static const struct acpi_rsdp *grp_rsdp(void)
{
    if (*(const volatile u32 *)0x090C == 0x54524945U)
    {
        u64 uefi_rsdp = *(const volatile u64 *)0x0910;
        const struct acpi_rsdp *cand = (const struct acpi_rsdp *)acpi_map_phys(uefi_rsdp, sizeof(struct acpi_rsdp));
        if (cand && memcmp(cand, "RSD PTR ", 8) == 0 && is_checksum_ok((const u8 *)cand, 20))
        {
            rsdp_phys__ = uefi_rsdp;
            return cand;
        }
    }
    u16 ebda_seg = *(const u16 *)0x040E;
    if (ebda_seg)
    {
        u64 ebda_addr = (u64)ebda_seg << 4;
        if (ebda_addr >= 0x80000 && ebda_addr < 0xA0000)
        {
            const struct acpi_rsdp *p = grp_rsdp_range(ebda_addr, ebda_addr + 1024);
            if (p)
                return p;
        }
    }
    return grp_rsdp_range(0x000E0000ULL, 0x00100000ULL);
}
static void acpi_inspect_sdt(const struct acpi_sdt_hdr *hdr, const struct acpi_fadt **out_fadt)
{
    if (!hdr)
        return;
    if (!madt__ && memcmp(hdr->sig_, "APIC", 4) == 0 &&
        hdr->len_ >= sizeof(struct acpi_madt) &&
        is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
        madt__ = (const struct acpi_madt *)hdr;
    else if (out_fadt && !*out_fadt && memcmp(hdr->sig_, "FACP", 4) == 0 && is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
        *out_fadt = (const struct acpi_fadt *)hdr;
    else if (hpet_phys_base__ == 0 && memcmp(hdr->sig_, "HPET", 4) == 0)
        acpi_parse_hpet(hdr);
    else if (mcfg_cnt__ == 0 && memcmp(hdr->sig_, "MCFG", 4) == 0)
        acpi_parse_mcfg(hdr);
    else if (memcmp(hdr->sig_, "VGIA", 4) == 0 && hdr->len_ >= sizeof(struct acpi_sdt_hdr) + 8 && is_checksum_ok((const u8 *)hdr, (int)hdr->len_))
        vmgenid_phys_base__ = *(const u64 *)((const u8 *)hdr + sizeof(struct acpi_sdt_hdr));
}
int acpi__init(void)
{
    serial__puts("kernel: ACPI: scanning for RSDP...\n");
    ioapic_cnt__ = 0;
    mcfg_cnt__ = 0;
    hpet_phys_base__ = 0;
    rsdp__ = grp_rsdp();
    if (!rsdp__)
    {
        serial__puts("kernel: ACPI: RSDP not found; using single core LAPIC\n");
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
    const struct acpi_fadt *fadt = 0;
    bool is_xsdt_ok = false;
    if (rsdp__->rev_ >= 2 && rsdp__->xsdt_addr_ != 0 &&
        rsdp__->len_ >= sizeof(struct acpi_rsdp) && rsdp__->len_ <= 4096U)
    {
        const u8 *rsdp_ext = (const u8 *)acpi_map_phys(rsdp_phys__, (u64)rsdp__->len_);
        if (rsdp_ext && is_checksum_ok(rsdp_ext, (int)rsdp__->len_))
            is_xsdt_ok = true;
    }
    if (is_xsdt_ok)
    {
        const struct acpi_sdt_hdr *xsdt = acpi_map_table(rsdp__->xsdt_addr_);
        if (xsdt && memcmp(xsdt->sig_, "XSDT", 4) == 0 &&
            is_checksum_ok((const u8 *)xsdt, (int)xsdt->len_))
        {
            int x_cnt = (int)((xsdt->len_ - sizeof(struct acpi_sdt_hdr)) / 8);
            const u64 *x_ents = (const u64 *)((const u8 *)xsdt + sizeof(struct acpi_sdt_hdr));
            for (int i = 0; i < x_cnt; i++)
            {
                if (x_ents[i] == 0)
                    continue;
                const struct acpi_sdt_hdr *hdr = acpi_map_table(x_ents[i]);
                acpi_inspect_sdt(hdr, &fadt);
            }
        }
    }
    if ((!madt__ || !fadt || hpet_phys_base__ == 0 || mcfg_cnt__ == 0) && rsdp__->rsdt_addr_ != 0)
    {
        const struct acpi_sdt_hdr *rsdt = acpi_map_table((u64)rsdp__->rsdt_addr_);
        if (!rsdt || memcmp(rsdt->sig_, "RSDT", 4) != 0 ||
            !is_checksum_ok((const u8 *)rsdt, (int)rsdt->len_))
        {
            serial__puts("kernel: ACPI: invalid RSDT table.\n");
            return 0;
        }
        int entry_cnt = (int)((rsdt->len_ - sizeof(struct acpi_sdt_hdr)) / 4);
        const u32 *entries = (const u32 *)((const u8 *)rsdt + sizeof(struct acpi_sdt_hdr));
        for (int i = 0; i < entry_cnt; i++)
        {
            if (entries[i] == 0)
                continue;
            const struct acpi_sdt_hdr *hdr = acpi_map_table((u64)entries[i]);
            acpi_inspect_sdt(hdr, &fadt);
        }
    }
    if (fadt)
        acpi_parse_fadt(fadt);
    if (mcfg_cnt__ > 0)
    {
        serial__puts("kernel: ACPI: MCFG discovered (");
        serial__put_dec((u64)mcfg_cnt__);
        serial__puts(" ECAM region(s), base=");
        serial__put_hex(mcfg_list__[0].base_addr_);
        serial__puts(")\n");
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
    {
        bsp_apic_id = lapic__fetch_id();
    }
    else
    {
        u32 eax = 0, ebx = 0, ecx = 0, edx = 0;
        __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1U));
        bsp_apic_id = (ebx >> 24) & 0xFFU;
    }
    smp_cpu_cnt__ = 0;
    const u8 *p = (const u8 *)madt__ + sizeof(struct acpi_madt);
    const u8 *end = (const u8 *)madt__ + madt__->hdr_.len_;
    while (p < end)
    {
        const struct acpi_madt_rec *rec = (const struct acpi_madt_rec *)p;
        if (rec->len_ < sizeof(struct acpi_madt_rec) || p + rec->len_ > end)
            break;
        if (rec->type_ == 0 && rec->len_ >= sizeof(struct acpi_madt_lapic))
        {
            const struct acpi_madt_lapic *lapic_rec = (const struct acpi_madt_lapic *)rec;
            if (((lapic_rec->flags_ & 1) || (lapic_rec->flags_ & 2)) && !has_cpu_apic_id(lapic_rec->apic_id_))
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
        else if (rec->type_ == 1 && rec->len_ >= sizeof(struct acpi_madt_ioapic))
        {
            const struct acpi_madt_ioapic *io_rec = (const struct acpi_madt_ioapic *)rec;
            if (ioapic_cnt__ == 0)
                ioapic_phys_base__ = io_rec->ioapic_addr_;
            if (ioapic_cnt__ < ACPI_MAX_IOAPICS)
            {
                ioapics__[ioapic_cnt__].id_ = io_rec->ioapic_id_;
                ioapics__[ioapic_cnt__].gsi_base_ = io_rec->gsi_base_;
                ioapics__[ioapic_cnt__].phys_addr_ = (u64)io_rec->ioapic_addr_;
                ioapic_cnt__++;
            }
        }
        else if (rec->type_ == 2 && rec->len_ >= sizeof(struct acpi_madt_iso))
        {
            const struct acpi_madt_iso *iso = (const struct acpi_madt_iso *)rec;
            extern void acpi_set_isa_iso__(u8 src, u32 gsi, u16 flags);
            if (iso->bus_ == 0 && iso->src_ < 16)
                acpi_set_isa_iso__(iso->src_, iso->gsi_, iso->flags_);
        }
        else if (rec->type_ == 5 && rec->len_ >= sizeof(struct acpi_madt_lapic_ovr))
        {
            const struct acpi_madt_lapic_ovr *ovr = (const struct acpi_madt_lapic_ovr *)rec;
            if (ovr->lapic_addr_ != 0)
                lapic_phys_base__ = ovr->lapic_addr_;
        }
        else if (rec->type_ == 9 && rec->len_ >= sizeof(struct acpi_madt_x2apic))
        {
            const struct acpi_madt_x2apic *x2 = (const struct acpi_madt_x2apic *)rec;
            if (((x2->flags_ & 1) || (x2->flags_ & 2)) && !has_cpu_apic_id(x2->x2apic_id_))
            {
                if (smp_cpu_cnt__ < MAX_CPUS)
                {
                    smp_cpus__[smp_cpu_cnt__].acpi_id_ = x2->acpi_uid_;
                    smp_cpus__[smp_cpu_cnt__].apic_id_ = x2->x2apic_id_;
                    smp_cpus__[smp_cpu_cnt__].flags_ = x2->flags_;
                    smp_cpus__[smp_cpu_cnt__].is_bsp_ = (x2->x2apic_id_ == bsp_apic_id);
                    smp_cpus__[smp_cpu_cnt__].is_online_ = smp_cpus__[smp_cpu_cnt__].is_bsp_;
                    smp_cpu_cnt__++;
                }
            }
        }
        p += rec->len_;
    }
    serial__puts("kernel: ACPI: MADT parsed; discovered ");
    serial__put_dec((u64)smp_cpu_cnt__);
    serial__puts(" CPU core(s), ");
    serial__put_dec((u64)ioapic_cnt__);
    serial__puts(" IOAPIC(s).\n");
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
u64 acpi__fetch_rsdp_phys(void)
{
    return rsdp_phys__;
}
u64 acpi__fetch_lapic_addr(void)
{
    return lapic_phys_base__;
}
u64 acpi__fetch_ioapic_addr(void)
{
    return ioapic_phys_base__;
}
int acpi__fetch_ioapic_cnt(void)
{
    return ioapic_cnt__;
}
const struct acpi_ioapic_info *acpi__fetch_ioapic(int idx)
{
    if (idx < 0 || idx >= ioapic_cnt__)
        return 0;
    return &ioapics__[idx];
}
int acpi__fetch_mcfg_cnt(void)
{
    return mcfg_cnt__;
}
const struct acpi_mcfg_alloc *acpi__fetch_mcfg(int idx)
{
    if (idx < 0 || idx >= mcfg_cnt__)
        return 0;
    return &mcfg_list__[idx];
}
u64 acpi__fetch_hpet_addr(void)
{
    return hpet_phys_base__;
}
bool acpi__fetch_pm_tmr(u16 *out_port, bool *out_is_32bit)
{
    if (acpi_pm_tmr_port__ == 0)
        return false;
    if (out_port)
        *out_port = acpi_pm_tmr_port__;
    if (out_is_32bit)
        *out_is_32bit = is_pm_tmr_32__;
    return true;
}
static const struct acpi_fadt *fadt__ = 0;
static u16 acpi_pm1a_cnt__ = 0;
static u16 acpi_pm1b_cnt__ = 0;
static u16 acpi_slp_typa__ = 0;
static u16 acpi_slp_typb__ = 0;
static bool acpi_has_s5__ = false;
static u32 acpi_smi_cmd__ = 0;
static u8 acpi_enable_cmd__ = 0;
static bool acpi_has_reset__ = false;
static u16 acpi_reset_port__ = 0;
static u8 acpi_reset_val__ = 0;
static void acpi_parse_fadt(const struct acpi_fadt *fadt)
{
    if (!fadt || fadt->hdr_.len_ < 72U)
        return;
    fadt__ = fadt;
    acpi_pm1a_cnt__ = (u16)fadt->pm1a_cnt_blk_;
    acpi_pm1b_cnt__ = (u16)fadt->pm1b_cnt_blk_;
    acpi_smi_cmd__ = fadt->smi_cmd_;
    acpi_enable_cmd__ = fadt->acpi_enable_;
    if (fadt->hdr_.len_ >= 220U &&
        fadt->x_pm_tmr_blk_.addr_space_id_ == 1U &&
        fadt->x_pm_tmr_blk_.addr_ != 0 &&
        fadt->x_pm_tmr_blk_.addr_ <= 0xFFFFULL)
    {
        acpi_pm_tmr_port__ = (u16)fadt->x_pm_tmr_blk_.addr_;
        is_pm_tmr_32__ = (fadt->flags_ & (1U << 8)) != 0;
    }
    else if (fadt->hdr_.len_ >= 96U && fadt->pm_tmr_blk_ != 0 && fadt->pm_tmr_len_ == 4U)
    {
        acpi_pm_tmr_port__ = (u16)fadt->pm_tmr_blk_;
        is_pm_tmr_32__ = (fadt->hdr_.len_ >= 116U) && ((fadt->flags_ & (1U << 8)) != 0);
    }
    if (fadt->hdr_.len_ >= 129U && (fadt->flags_ & (1U << 10)) &&
        fadt->reset_reg_.addr_space_id_ == 1U && fadt->reset_reg_.addr_ != 0)
    {
        acpi_has_reset__ = true;
        acpi_reset_port__ = (u16)fadt->reset_reg_.addr_;
        acpi_reset_val__ = fadt->reset_value_;
    }
    u64 dsdt_phys = (fadt->hdr_.len_ >= 148U && fadt->x_dsdt_addr_ != 0) ? fadt->x_dsdt_addr_ : (u64)fadt->dsdt_addr_;
    const struct acpi_sdt_hdr *dsdt = acpi_map_table(dsdt_phys);
    if (!dsdt || memcmp(dsdt->sig_, "DSDT", 4) != 0 || dsdt->len_ <= sizeof(struct acpi_sdt_hdr) || !is_checksum_ok((const u8 *)dsdt, (int)dsdt->len_))
        return;
    const u8 *aml = (const u8 *)dsdt + sizeof(struct acpi_sdt_hdr);
    u32 aml_len = dsdt->len_ - (u32)sizeof(struct acpi_sdt_hdr);
    for (u32 i = 0; i + 8 < aml_len; i++)
    {
        if (aml[i] == '_' && aml[i + 1] == 'S' && aml[i + 2] == '5' && aml[i + 3] == '_')
        {
            u32 j = i + 4;
            if (j < aml_len && aml[j] == 0x12)
            {
                j++;
                u8 pkg_len_byte = aml[j++];
                u32 follow = (u32)(pkg_len_byte >> 6);
                j += follow;
                if (j + 1 < aml_len)
                {
                    j++;
                    if (j < aml_len && aml[j] == 0x0A && j + 1 < aml_len)
                    {
                        acpi_slp_typa__ = aml[j + 1];
                        j += 2;
                    }
                    else if (j < aml_len && (aml[j] == 0x00 || aml[j] == 0x01))
                    {
                        acpi_slp_typa__ = aml[j];
                        j += 1;
                    }
                    else if (j + 2 < aml_len && aml[j] == 0x0B)
                    {
                        acpi_slp_typa__ = (u16)(aml[j + 1] | ((u16)aml[j + 2] << 8));
                        j += 3;
                    }
                    if (j < aml_len && aml[j] == 0x0A && j + 1 < aml_len)
                        acpi_slp_typb__ = aml[j + 1];
                    else if (j < aml_len && (aml[j] == 0x00 || aml[j] == 0x01))
                        acpi_slp_typb__ = aml[j];
                    else
                        acpi_slp_typb__ = acpi_slp_typa__;
                    acpi_has_s5__ = true;
                    break;
                }
            }
        }
    }
}
static u32 acpi_isa_gsi__[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
static u16 acpi_isa_flags__[16] = {0};
void acpi_set_isa_iso__(u8 src, u32 gsi, u16 flags)
{
    if (src < 16)
    {
        acpi_isa_gsi__[src] = gsi;
        acpi_isa_flags__[src] = flags;
    }
}
u32 acpi__map_isa_irq(u8 isa_irq)
{
    return (isa_irq < 16) ? acpi_isa_gsi__[isa_irq] : (u32)isa_irq;
}
u32 acpi__map_isa_irq_flags(u8 isa_irq, u16 *out_flags)
{
    if (out_flags)
        *out_flags = (isa_irq < 16) ? acpi_isa_flags__[isa_irq] : 0U;
    return acpi__map_isa_irq(isa_irq);
}
bool acpi__shutdown(void)
{
    if (uacpi_bridge__shutdown())
        return true;
    if (!acpi_has_s5__ || acpi_pm1a_cnt__ == 0)
        return false;
    if (acpi_smi_cmd__ != 0 && acpi_enable_cmd__ != 0)
    {
        u16 pm1_val;
        __asm__ __volatile__("inw %1, %0" : "=a"(pm1_val) : "Nd"(acpi_pm1a_cnt__));
        if (!(pm1_val & 1U))
            __asm__ __volatile__("outb %0, %1" : : "a"(acpi_enable_cmd__), "Nd"((u16)acpi_smi_cmd__));
    }
    u16 cmd_a = (u16)((acpi_slp_typa__ << 10) | (1U << 13));
    __asm__ __volatile__("outw %0, %1" : : "a"(cmd_a), "Nd"(acpi_pm1a_cnt__));
    if (acpi_pm1b_cnt__ != 0)
    {
        u16 cmd_b = (u16)((acpi_slp_typb__ << 10) | (1U << 13));
        __asm__ __volatile__("outw %0, %1" : : "a"(cmd_b), "Nd"(acpi_pm1b_cnt__));
    }
    return true;
}
bool acpi__reboot(void)
{
    if (uacpi_bridge__reboot())
        return true;
    if (!acpi_has_reset__ || acpi_reset_port__ == 0)
        return false;
    __asm__ __volatile__("outb %0, %1" : : "a"(acpi_reset_val__), "Nd"(acpi_reset_port__));
    return true;
}
u64 acpi__fetch_vmgenid_phys(void)
{
    return vmgenid_phys_base__;
}

// end