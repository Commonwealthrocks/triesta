// pci.c
// last updated: 21/12/2026
#include "pci.h"
#include "ahci.h"
#include "ata.h"
#include "blkdev.h"
#include "e1000.h"
#include "netdev.h"
#include "nvme.h"
#include "r8169.h"
#include "virtio_blk.h"
#include "virtio_net.h"
#include "virtio_rng.h"
#include "xhci.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "drivers/terminal.h"
#include "arch/acpi.h"
#include "arch/apic.h"
#include "arch/ioapic.h"
#include "arch/uacpi_bridge.h"
#include "mm/vmm.h"
#define PCI_MAX_CACHED_DEVS 64
#define PCI_CAP_MSI 0x05U
#define PCI_CAP_MSIX 0x11U
static struct pci_dev_info pci_devs__[PCI_MAX_CACHED_DEVS];
static int pci_dev_cnt__ = 0;
static smp_spinlock_t pci_cfg_lock__ = SMP_SPINLOCK_INIT;
static smp_spinlock_t pci_ecam_lock__ = SMP_SPINLOCK_INIT;
static volatile u8 *ecam_bus_va__[256];
static bool has_ecam_cfg__ = false;
static bool pci__bus_has_mcfg(u8 bus, u64 *out_bus_phys)
{
    int cnt = acpi__fetch_mcfg_cnt();
    for (int i = 0; i < cnt; i++)
    {
        const struct acpi_mcfg_alloc *m = acpi__fetch_mcfg(i);
        if (m && m->seg_group_ == 0 && bus >= m->start_bus_ && bus <= m->end_bus_)
        {
            u64 bus_off = (u64)bus << 20;
            if (m->base_addr_ > ~0ULL - bus_off)
                return false;
            if (out_bus_phys)
                *out_bus_phys = m->base_addr_ + bus_off;
            return true;
        }
    }
    return false;
}
static volatile u8 *pci__ecam_bus_va(u8 bus)
{
    if (!has_ecam_cfg__)
        return 0;
    volatile u8 *va = __atomic_load_n(&ecam_bus_va__[bus], __ATOMIC_ACQUIRE);
    if (va)
        return va;
    u64 bus_phys = 0;
    if (!pci__bus_has_mcfg(bus, &bus_phys))
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pci_ecam_lock__, &flags);
    va = ecam_bus_va__[bus];
    if (!va)
    {
        va = (volatile u8 *)vmm__map_mmio(bus_phys, 0x100000ULL);
        if (va)
            __atomic_store_n(&ecam_bus_va__[bus], va, __ATOMIC_RELEASE);
    }
    spin_unlock_irqrestore(&pci_ecam_lock__, flags);
    return va;
}
bool is_pci_ecam_active(void)
{
    return has_ecam_cfg__;
}
int pci__fetch_devs(struct pci_dev_info *out, int max_devs)
{
    if (!out || max_devs <= 0)
        return 0;
    int count = (pci_dev_cnt__ < max_devs) ? pci_dev_cnt__ : max_devs;
    for (int i = 0; i < count; i++)
        out[i] = pci_devs__[i];
    return count;
}
u32 pci__fetch_ext_cfg32(u8 bus, u8 slot, u8 func, u16 off)
{
    if (slot >= 32U || func >= 8U || off >= 4096U)
        return 0xFFFFFFFFU;
    u16 aligned = (u16)(off & 0x0FFCU);
    volatile u8 *bus_va = pci__ecam_bus_va(bus);
    if (bus_va)
    {
        u64 dev_off = ((u64)slot << 15) | ((u64)func << 12) | (u64)aligned;
        return *(const volatile u32 *)(bus_va + dev_off);
    }
    if (aligned >= 256U)
        return 0xFFFFFFFFU;
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (u32)aligned | 0x80000000U;
    irq_flags_t flags;
    spin_lock_irqsave(&pci_cfg_lock__, &flags);
    outl(PCI_CFG_ADDRESS, addr);
    u32 val = inl(PCI_CFG_DATA);
    spin_unlock_irqrestore(&pci_cfg_lock__, flags);
    return val;
}
void pci__write_ext_cfg32(u8 bus, u8 slot, u8 func, u16 off, u32 val)
{
    if (slot >= 32U || func >= 8U || off >= 4096U)
        return;
    u16 aligned = (u16)(off & 0x0FFCU);
    volatile u8 *bus_va = pci__ecam_bus_va(bus);
    if (bus_va)
    {
        u64 dev_off = ((u64)slot << 15) | ((u64)func << 12) | (u64)aligned;
        *(volatile u32 *)(bus_va + dev_off) = val;
        return;
    }
    if (aligned >= 256U)
        return;
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (u32)aligned | 0x80000000U;
    irq_flags_t flags;
    spin_lock_irqsave(&pci_cfg_lock__, &flags);
    outl(PCI_CFG_ADDRESS, addr);
    outl(PCI_CFG_DATA, val);
    spin_unlock_irqrestore(&pci_cfg_lock__, flags);
}
u32 pci__fetch_cfg32(u8 bus, u8 slot, u8 func, u8 off)
{
    return pci__fetch_ext_cfg32(bus, slot, func, (u16)off);
}
u16 pci__fetch_cfg16(u8 bus, u8 slot, u8 func, u8 off)
{
    u32 v = pci__fetch_ext_cfg32(bus, slot, func, (u16)off);
    return (u16)((v >> ((off & 2) * 8)) & 0xFFFFU);
}
u8 pci__fetch_cfg8(u8 bus, u8 slot, u8 func, u8 off)
{
    u32 v = pci__fetch_ext_cfg32(bus, slot, func, (u16)off);
    return (u8)((v >> ((off & 3) * 8)) & 0xFFU);
}
void pci__write_cfg32(u8 bus, u8 slot, u8 func, u8 off, u32 val)
{
    pci__write_ext_cfg32(bus, slot, func, (u16)off, val);
}
void pci__write_cfg8(u8 bus, u8 slot, u8 func, u8 off, u8 val)
{
    if (slot >= 32U || func >= 8U)
        return;
    volatile u8 *bus_va = pci__ecam_bus_va(bus);
    if (bus_va)
    {
        u64 dev_off = ((u64)slot << 15) | ((u64)func << 12) | (u64)off;
        *(volatile u8 *)(bus_va + dev_off) = val;
        return;
    }
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (u32)(off & 0xFCU) | 0x80000000U;
    irq_flags_t flags;
    spin_lock_irqsave(&pci_cfg_lock__, &flags);
    outl(PCI_CFG_ADDRESS, addr);
    outb((u16)(PCI_CFG_DATA + (off & 3U)), val);
    spin_unlock_irqrestore(&pci_cfg_lock__, flags);
}
void pci__write_cfg16(u8 bus, u8 slot, u8 func, u8 off, u16 val)
{
    if (slot >= 32U || func >= 8U)
        return;
    u8 aligned16 = (u8)(off & 0xFEU);
    volatile u8 *bus_va = pci__ecam_bus_va(bus);
    if (bus_va)
    {
        u64 dev_off = ((u64)slot << 15) | ((u64)func << 12) | (u64)aligned16;
        *(volatile u16 *)(bus_va + dev_off) = val;
        return;
    }
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (u32)(off & 0xFCU) | 0x80000000U;
    irq_flags_t flags;
    spin_lock_irqsave(&pci_cfg_lock__, &flags);
    outl(PCI_CFG_ADDRESS, addr);
    outw((u16)(PCI_CFG_DATA + (aligned16 & 2U)), val);
    spin_unlock_irqrestore(&pci_cfg_lock__, flags);
}
void pci__enable_bus_master(u8 bus, u8 slot, u8 func)
{
    volatile u8 *bus_va = pci__ecam_bus_va(bus);
    irq_flags_t flags;
    spin_lock_irqsave(&pci_cfg_lock__, &flags);
    u32 d = 0;
    if (bus_va)
    {
        u64 dev_off = ((u64)slot << 15) | ((u64)func << 12) | 0x04ULL;
        u16 cmd = *(const volatile u16 *)(bus_va + dev_off);
        *(volatile u16 *)(bus_va + dev_off) = (u16)(cmd | 0x07U);
    }
    else
    {
        u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | 0x04U | 0x80000000U;
        outl(PCI_CFG_ADDRESS, addr);
        d = inl(PCI_CFG_DATA);
        outl(PCI_CFG_ADDRESS, addr);
        outw(PCI_CFG_DATA, (u16)((d & 0xFFFFU) | 0x07U));
    }
    spin_unlock_irqrestore(&pci_cfg_lock__, flags);
}
bool pci__fetch_bar(u8 bus, u8 slot, u8 func, int bar_idx, u64 *out_phys, bool *out_is_io)
{
    if (!out_phys || !out_is_io || bar_idx < 0 || bar_idx > 5)
        return false;
    u8 reg = (u8)(0x10 + bar_idx * 4);
    u32 lo = pci__fetch_cfg32(bus, slot, func, reg);
    if (lo == 0 || lo == 0xFFFFFFFFU)
        return false;
    if (lo & 1U)
    {
        *out_is_io = true;
        *out_phys = (u64)(lo & ~0x3U);
        return true;
    }
    *out_is_io = false;
    u32 btype = (lo >> 1) & 0x3U;
    u64 addr = (u64)(lo & ~0xFULL);
    if (btype == 2U && bar_idx < 5)
    {
        u32 hi = pci__fetch_cfg32(bus, slot, func, (u8)(reg + 4));
        addr |= ((u64)hi << 32);
    }
    *out_phys = addr;
    return addr != 0;
}
// locked: caller holds pci_cfg_lock__ ->
static u32 pci__raw_read32__(volatile u8 *bus_va, u8 bus, u8 slot, u8 func, u8 off)
{
    u8 aligned = (u8)(off & 0xFCU);
    if (bus_va)
    {
        u64 dev_off = ((u64)slot << 15) | ((u64)func << 12) | (u64)aligned;
        return *(const volatile u32 *)(bus_va + dev_off);
    }
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (u32)aligned | 0x80000000U;
    outl(PCI_CFG_ADDRESS, addr);
    return inl(PCI_CFG_DATA);
}
// locked: caller holds pci_cfg_lock__ ->
static void pci__raw_write32__(volatile u8 *bus_va, u8 bus, u8 slot, u8 func, u8 off, u32 val)
{
    u8 aligned = (u8)(off & 0xFCU);
    if (bus_va)
    {
        u64 dev_off = ((u64)slot << 15) | ((u64)func << 12) | (u64)aligned;
        *(volatile u32 *)(bus_va + dev_off) = val;
        return;
    }
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (u32)aligned | 0x80000000U;
    outl(PCI_CFG_ADDRESS, addr);
    outl(PCI_CFG_DATA, val);
}
// locked: caller holds pci_cfg_lock__ ->
static void pci__raw_write16__(volatile u8 *bus_va, u8 bus, u8 slot, u8 func, u8 off, u16 val)
{
    u8 aligned16 = (u8)(off & 0xFEU);
    if (bus_va)
    {
        u64 dev_off = ((u64)slot << 15) | ((u64)func << 12) | (u64)aligned16;
        *(volatile u16 *)(bus_va + dev_off) = val;
        return;
    }
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (u32)(off & 0xFCU) | 0x80000000U;
    outl(PCI_CFG_ADDRESS, addr);
    outw((u16)(PCI_CFG_DATA + (aligned16 & 2U)), val);
}
bool pci__fetch_bar_size(u8 bus, u8 slot, u8 func, int bar_idx, u64 *out_phys, u64 *out_size, bool *out_is_io)
{
    if (!out_phys || !out_size || !out_is_io || bar_idx < 0 || bar_idx > 5 || slot >= 32U || func >= 8U)
        return false;
    volatile u8 *bus_va = pci__ecam_bus_va(bus);
    u8 reg = (u8)(0x10 + bar_idx * 4);
    irq_flags_t flags;
    spin_lock_irqsave(&pci_cfg_lock__, &flags);
    if (bar_idx > 0)
    {
        u32 prev_lo = pci__raw_read32__(bus_va, bus, slot, func, (u8)(reg - 4));
        if (prev_lo != 0xFFFFFFFFU && !(prev_lo & 1U) && ((prev_lo >> 1) & 0x3U) == 2U)
        {
            spin_unlock_irqrestore(&pci_cfg_lock__, flags);
            return false;
        }
    }
    u16 orig_cmd = (u16)(pci__raw_read32__(bus_va, bus, slot, func, 0x04) & 0xFFFFU);
    u32 orig_lo = pci__raw_read32__(bus_va, bus, slot, func, reg);
    if (orig_lo == 0 || orig_lo == 0xFFFFFFFFU)
    {
        spin_unlock_irqrestore(&pci_cfg_lock__, flags);
        return false;
    }
    bool is_io = (orig_lo & 1U) != 0;
    bool is_64 = (!is_io && ((orig_lo >> 1) & 0x3U) == 2U && bar_idx < 5);
    u32 orig_hi = is_64 ? pci__raw_read32__(bus_va, bus, slot, func, (u8)(reg + 4)) : 0U;
    pci__raw_write16__(bus_va, bus, slot, func, 0x04, (u16)(orig_cmd & ~0x0003U));
    pci__raw_write32__(bus_va, bus, slot, func, reg, 0xFFFFFFFFU);
    u32 mask_lo = pci__raw_read32__(bus_va, bus, slot, func, reg);
    u32 mask_hi = 0xFFFFFFFFU;
    if (is_64)
    {
        pci__raw_write32__(bus_va, bus, slot, func, (u8)(reg + 4), 0xFFFFFFFFU);
        mask_hi = pci__raw_read32__(bus_va, bus, slot, func, (u8)(reg + 4));
        pci__raw_write32__(bus_va, bus, slot, func, (u8)(reg + 4), orig_hi);
    }
    pci__raw_write32__(bus_va, bus, slot, func, reg, orig_lo);
    pci__raw_write16__(bus_va, bus, slot, func, 0x04, orig_cmd);
    spin_unlock_irqrestore(&pci_cfg_lock__, flags);
    *out_is_io = is_io;
    if (is_io)
    {
        u32 io_mask = mask_lo & ~0x3U;
        if (io_mask == 0 || mask_lo == 0xFFFFFFFFU)
            return false;
        *out_phys = (u64)(orig_lo & ~0x3U);
        u32 sz32 = (~io_mask + 1U) & 0xFFFFU;
        *out_size = (u64)sz32;
        return *out_phys != 0 && *out_size != 0;
    }
    u64 addr = (u64)(orig_lo & ~0xFULL);
    if (is_64)
        addr |= ((u64)orig_hi << 32);
    u64 mask64 = ((u64)mask_hi << 32) | (u64)(mask_lo & ~0xFULL);
    if (mask64 == 0 || (mask_lo & ~0xFULL) == 0)
        return false;
    *out_phys = addr;
    *out_size = (~mask64) + 1ULL;
    return addr != 0 && *out_size != 0;
}
static u8 pci__cap_offset(u8 bus, u8 slot, u8 func, u8 target_id)
{
    u16 st = pci__fetch_cfg16(bus, slot, func, 0x06);
    if (!(st & (1U << 4)))
        return 0;
    u8 cap_ptr = pci__fetch_cfg8(bus, slot, func, 0x34) & 0xFCU;
    for (int hop = 0; hop < 48 && cap_ptr >= 0x40U; hop++)
    {
        u8 id = pci__fetch_cfg8(bus, slot, func, cap_ptr);
        if (id == target_id)
            return cap_ptr;
        cap_ptr = pci__fetch_cfg8(bus, slot, func, (u8)(cap_ptr + 1)) & 0xFCU;
    }
    return 0;
}
bool pci__enable_msix_vecs(u8 bus, u8 slot, u8 func, u8 base_vec, int count, u32 apic_id)
{
    if (count <= 0 || (u32)base_vec < 32U || (u32)base_vec + (u32)count > 256U)
        return false;
    u8 cap = pci__cap_offset(bus, slot, func, PCI_CAP_MSIX);
    if (cap < 0x40U || cap > 0xF4U)
        return false;
    u16 ctrl = pci__fetch_cfg16(bus, slot, func, (u8)(cap + 2));
    u32 table_sz = (u32)(ctrl & 0x07FFU) + 1U;
    if ((u32)count > table_sz)
        return false;
    u32 tbl_reg = pci__fetch_cfg32(bus, slot, func, (u8)(cap + 4));
    int bir = (int)(tbl_reg & 0x7U);
    u32 tbl_off = tbl_reg & ~0x7U;
    if (bir < 0 || bir > 5)
        return false;
    u64 bar_phys = 0;
    u64 bar_size = 0;
    bool is_io = false;
    if (!pci__fetch_bar_size(bus, slot, func, bir, &bar_phys, &bar_size, &is_io) || is_io || bar_phys == 0 || bar_size == 0)
        return false;
    u64 tbl_bytes = (u64)table_sz * 16ULL;
    if ((u64)tbl_off > bar_size || tbl_bytes > bar_size - (u64)tbl_off || bar_phys > ~0ULL - (u64)tbl_off)
        return false;
    volatile u32 *tbl = (volatile u32 *)vmm__map_mmio(bar_phys + (u64)tbl_off, tbl_bytes);
    if (!tbl)
        return false;
    u16 cmd = pci__fetch_cfg16(bus, slot, func, 0x04);
    pci__write_cfg16(bus, slot, func, 0x04, (u16)((cmd | 0x02U) | (1U << 10)));
    u8 msi_cap = pci__cap_offset(bus, slot, func, PCI_CAP_MSI);
    if (msi_cap >= 0x40U && msi_cap <= 0xF4U)
    {
        u16 msi_ctrl = pci__fetch_cfg16(bus, slot, func, (u8)(msi_cap + 2));
        if (msi_ctrl & 1U)
            pci__write_cfg16(bus, slot, func, (u8)(msi_cap + 2), (u16)(msi_ctrl & ~1U));
    }
    ctrl |= (u16)((1U << 15) | (1U << 14));
    pci__write_cfg16(bus, slot, func, (u8)(cap + 2), ctrl);
    for (u32 i = 0; i < table_sz; i++)
        tbl[i * 4U + 3U] = 1U;
    u32 msg_addr = 0xFEE00000U | ((apic_id & 0xFFU) << 12);
    for (int i = 0; i < count; i++)
    {
        u32 base = (u32)i * 4U;
        tbl[base + 0U] = msg_addr;
        tbl[base + 1U] = 0U;
        tbl[base + 2U] = (u32)(base_vec + i);
        tbl[base + 3U] = 0U;
    }
    ctrl &= (u16) ~(1U << 14);
    pci__write_cfg16(bus, slot, func, (u8)(cap + 2), ctrl);
    serial__puts("pci: MSI-X enabled on ");
    serial__put_dec(bus);
    serial__putc(':');
    serial__put_dec(slot);
    serial__putc('.');
    serial__put_dec(func);
    serial__puts(" (vec=");
    serial__put_dec(base_vec);
    serial__puts(")\n");
    return true;
}
bool pci__enable_msix(u8 bus, u8 slot, u8 func, u8 vector, u32 apic_id)
{
    return pci__enable_msix_vecs(bus, slot, func, vector, 1, apic_id);
}
bool is_pci_msix_enabled(u8 bus, u8 slot, u8 func)
{
    u8 cap = pci__cap_offset(bus, slot, func, PCI_CAP_MSIX);
    if (cap < 0x40U || cap > 0xF4U)
        return false;
    return (pci__fetch_cfg16(bus, slot, func, (u8)(cap + 2)) & (1U << 15)) != 0;
}
bool pci__enable_msi(u8 bus, u8 slot, u8 func, u8 vector, u8 apic_id)
{
    if (vector < 32U)
        return false;
    u8 cap_ptr = pci__cap_offset(bus, slot, func, PCI_CAP_MSI);
    if (cap_ptr < 0x40U || cap_ptr > 0xF4U)
        return false;
    u16 ctrl = pci__fetch_cfg16(bus, slot, func, (u8)(cap_ptr + 2));
    bool is_64 = (ctrl & (1U << 7)) != 0;
    bool has_pvm = (ctrl & (1U << 8)) != 0;
    u32 cap_sz = is_64 ? (has_pvm ? 24U : 16U) : (has_pvm ? 20U : 12U);
    if ((u32)cap_ptr + cap_sz > 256U)
        return false;
    u8 msix_cap = pci__cap_offset(bus, slot, func, PCI_CAP_MSIX);
    if (msix_cap >= 0x40U && msix_cap <= 0xF4U)
    {
        u16 msix_ctrl = pci__fetch_cfg16(bus, slot, func, (u8)(msix_cap + 2));
        if (msix_ctrl & (1U << 15))
            pci__write_cfg16(bus, slot, func, (u8)(msix_cap + 2), (u16)(msix_ctrl & ~(1U << 15)));
    }
    u32 msg_addr = 0xFEE00000U | ((u32)apic_id << 12);
    pci__write_cfg32(bus, slot, func, (u8)(cap_ptr + 4), msg_addr);
    if (is_64)
    {
        pci__write_cfg32(bus, slot, func, (u8)(cap_ptr + 8), 0);
        pci__write_cfg16(bus, slot, func, (u8)(cap_ptr + 12), vector);
        if (has_pvm)
            pci__write_cfg32(bus, slot, func, (u8)(cap_ptr + 16), 0);
    }
    else
    {
        pci__write_cfg16(bus, slot, func, (u8)(cap_ptr + 8), vector);
        if (has_pvm)
            pci__write_cfg32(bus, slot, func, (u8)(cap_ptr + 12), 0);
    }
    ctrl = (u16)((ctrl & ~0x0070U) | 0x0001U);
    pci__write_cfg16(bus, slot, func, (u8)(cap_ptr + 2), ctrl);
    u16 cmd = pci__fetch_cfg16(bus, slot, func, 0x04);
    pci__write_cfg16(bus, slot, func, 0x04, (u16)(cmd | (1U << 10)));
    return true;
}
static bool is_intel_e1000_dev(u16 vendor, u16 device)
{
    if (vendor != 0x8086U)
        return false;
    static const u16 ids[] = {0x100EU, 0x100FU, 0x1019U, 0x107CU, 0x10D3U};
    for (usize i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
    {
        if (device == ids[i])
            return true;
    }
    return false;
}
static bool is_realtek_r8169_dev(u16 vendor, u16 device)
{
    if (vendor != 0x10ECU)
        return false;
    static const u16 ids[] = {0x8168U, 0x8169U, 0x8161U, 0x8136U};
    for (usize i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
    {
        if (device == ids[i])
            return true;
    }
    return false;
}
bool pci__setup_irq(u8 bus, u8 slot, u8 func, void (*fn)(void *), void *ctx, u8 *out_vec, bool *out_is_msi)
{
    if (!fn)
        return false;
    u32 bsp_apic = is_apic_enabled() ? lapic__fetch_id() : 0U;
    u8 vec = irq__alloc_vector();
    if (vec != 0 && irq__register(vec, fn, ctx))
    {
        if (pci__enable_msix(bus, slot, func, vec, bsp_apic) ||
            pci__enable_msi(bus, slot, func, vec, (u8)(bsp_apic & 0xFFU)))
        {
            if (out_vec)
                *out_vec = vec;
            if (out_is_msi)
                *out_is_msi = true;
            return true;
        }
        irq__free_vector(vec);
    }
    else if (vec != 0)
    {
        irq__free_vector(vec);
    }
    u8 irq_line = pci__fetch_cfg8(bus, slot, func, 0x3C);
    u8 irq_pin = pci__fetch_cfg8(bus, slot, func, 0x3D);
    if (irq_pin >= 1 && irq_pin <= 4 && is_ioapic_ready())
    {
        u32 gsi = 0;
        bool is_level = true;
        bool is_low = true;
        bool has_route = uacpi_bridge__route_pci_irq(bus, slot, (u8)(irq_pin - 1U), &gsi, &is_level, &is_low);
        if (!has_route && irq_line < 16)
        {
            gsi = acpi__map_isa_irq(irq_line);
            has_route = true;
        }
        if (has_route)
        {
            u8 gsi_vec = irq__alloc_gsi_vector(gsi);
            if (gsi_vec != 0 && irq__register(gsi_vec, fn, ctx))
            {
                u16 cmd = pci__fetch_cfg16(bus, slot, func, 0x04);
                pci__write_cfg16(bus, slot, func, 0x04, (u16)(cmd & ~(1U << 10)));
                ioapic__route_irq_ex(gsi, gsi_vec, bsp_apic, is_level, is_low);
                if (out_vec)
                    *out_vec = gsi_vec;
                if (out_is_msi)
                    *out_is_msi = false;
                return true;
            }
        }
    }
    return false;
}
static void pci__scan_bus(u8 bus, bool bus_todo[256], bool bus_done[256])
{
    bus_done[bus] = true;
    for (u8 slot = 0; slot < 32; slot++)
    {
        u16 vendor = pci__fetch_cfg16(bus, slot, 0, 0);
        if (vendor == 0xFFFFU)
            continue;
        u8 hdr = pci__fetch_cfg8(bus, slot, 0, 0x0E);
        u8 max_func = (hdr & 0x80U) ? 8 : 1;
        for (u8 func = 0; func < max_func; func++)
        {
            vendor = pci__fetch_cfg16(bus, slot, func, 0);
            if (vendor == 0xFFFFU)
                continue;
            u8 fhdr = pci__fetch_cfg8(bus, slot, func, 0x0E) & 0x7FU;
            if (fhdr == 1U)
            {
                u8 sec_bus = pci__fetch_cfg8(bus, slot, func, 0x19);
                u8 sub_bus = pci__fetch_cfg8(bus, slot, func, 0x1A);
                if (sec_bus > 0 && sub_bus >= sec_bus)
                {
                    for (u16 b = sec_bus; b <= sub_bus; b++)
                    {
                        if (!bus_done[b])
                            bus_todo[b] = true;
                    }
                }
            }
            u16 device = pci__fetch_cfg16(bus, slot, func, 2);
            u32 class_rev = pci__fetch_cfg32(bus, slot, func, 0x08);
            u8 base_class = (u8)((class_rev >> 24) & 0xFF);
            u8 sub_class = (u8)((class_rev >> 16) & 0xFF);
            u8 prog_if = (u8)((class_rev >> 8) & 0xFF);
            const char *drv_name = "none";
            if (base_class == 0x01 && sub_class == 0x01 && (prog_if & 0x80))
            {
                drv_name = "ata-bmide";
                u32 bar4 = pci__fetch_cfg32(bus, slot, func, 0x20);
                u16 bm_base = (u16)(bar4 & 0xFFFCU);
                if ((bar4 & 0x1U) && bm_base != 0)
                {
                    u16 cmd = pci__fetch_cfg16(bus, slot, func, 0x04);
                    pci__write_cfg16(bus, slot, func, 0x04, (u16)(cmd | 0x05U));
                    ata__init_bmide(bm_base);
                }
            }
            else if (base_class == 0x01 && sub_class == 0x06 && prog_if == 0x01)
            {
                drv_name = "ahci";
                term__print("pci: AHCI SATA controller initialized\n");
                ahci__init_dev(bus, slot, func);
            }
            else if (base_class == 0x01 && sub_class == 0x08 && prog_if == 0x02)
            {
                drv_name = "nvme";
                term__print("pci: NVMe SSD controller initialized\n");
                nvme__init_dev(bus, slot, func);
            }
            else if (base_class == 0x0C && sub_class == 0x03 && prog_if == 0x30)
            {
                drv_name = "xhci";
                term__print("pci: xHCI USB controller initialized\n");
                xhci__init_dev(bus, slot, func);
            }
            if (is_intel_e1000_dev(vendor, device))
            {
                drv_name = "e1000";
                term__print("pci: Intel PRO / 1000 (e1000) initialized\n");
                e1000__init_dev(bus, slot, func);
            }
            else if (is_realtek_r8169_dev(vendor, device))
            {
                drv_name = "r8169";
                term__print("pci: Realtek RTL8168 / 8169 GbE initialized\n");
                r8169__init_dev(bus, slot, func);
            }
            else if (vendor == 0x1AF4U && (device == 0x1000U || device == 0x1041U))
            {
                drv_name = "virtio-net";
                term__print("pci: VirtIO-net controller initialized\n");
                vnet__init_dev(bus, slot, func);
            }
            else if (vendor == 0x1AF4U && (device == 0x1001U || device == 0x1042U))
            {
                drv_name = "virtio-blk";
                term__print("pci: VirtIO-blk storage controller initialized\n");
                virtio_blk__init_dev(bus, slot, func);
            }
            else if (vendor == 0x1AF4U && (device == 0x1005U || device == 0x1044U))
            {
                drv_name = "virtio-rng";
                term__print("pci: VirtIO-RNG entropy device initialized\n");
                virtio_rng__init_dev(bus, slot, func);
            }
            if (pci_dev_cnt__ < PCI_MAX_CACHED_DEVS)
            {
                struct pci_dev_info *ent = &pci_devs__[pci_dev_cnt__++];
                ent->bus_ = bus;
                ent->slot_ = slot;
                ent->func_ = func;
                ent->vendor_ = vendor;
                ent->device_ = device;
                ent->base_class_ = base_class;
                ent->sub_class_ = sub_class;
                ent->prog_if_ = prog_if;
                ent->driver_ = drv_name;
            }
        }
    }
}
void pci__init_ecam(void)
{
    for (int i = 0; i < 256; i++)
        ecam_bus_va__[i] = 0;
    has_ecam_cfg__ = pci__bus_has_mcfg(0, 0);
    if (has_ecam_cfg__)
        serial__puts("kernel: PCIe ECAM enabled via ACPI MCFG\n");
}
void pci__init(void)
{
    blk__init();
    netdev__init();
    ata__probe_all();
    pci_dev_cnt__ = 0;
    if (!has_ecam_cfg__)
        pci__init_ecam();
    term__print("pci: scanning PCI bus...\n");
    bool bus_todo[256];
    bool bus_done[256];
    for (int i = 0; i < 256; i++)
    {
        bus_todo[i] = !has_ecam_cfg__;
        bus_done[i] = false;
    }
    bus_todo[0] = true;
    bool has_more = true;
    while (has_more)
    {
        has_more = false;
        for (int b = 0; b < 256; b++)
        {
            if (bus_todo[b] && !bus_done[b])
            {
                bus_todo[b] = false;
                pci__scan_bus((u8)b, bus_todo, bus_done);
                has_more = true;
            }
        }
    }
}

// end