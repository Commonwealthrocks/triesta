// pci.c
// last updated: 13/12/2026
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
#include "drivers/terminal.h"
#include "arch/acpi.h"
#include "arch/apic.h"
#include "arch/ioapic.h"
#define PCI_MAX_CACHED_DEVS 64
static struct pci_dev_info pci_devs__[PCI_MAX_CACHED_DEVS];
static int pci_dev_cnt__ = 0;
int pci__fetch_devs(struct pci_dev_info *out, int max_devs)
{
    if (!out || max_devs <= 0)
        return 0;
    int count = (pci_dev_cnt__ < max_devs) ? pci_dev_cnt__ : max_devs;
    for (int i = 0; i < count; i++)
        out[i] = pci_devs__[i];
    return count;
}
u32 pci__fetch_cfg32(u8 bus, u8 slot, u8 func, u8 off)
{
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (off & 0xFCU) | 0x80000000U;
    outl(PCI_CFG_ADDRESS, addr);
    return inl(PCI_CFG_DATA);
}
u16 pci__fetch_cfg16(u8 bus, u8 slot, u8 func, u8 off)
{
    u32 v = pci__fetch_cfg32(bus, slot, func, off);
    return (u16)((v >> ((off & 2) * 8)) & 0xFFFFU);
}
u8 pci__fetch_cfg8(u8 bus, u8 slot, u8 func, u8 off)
{
    u32 v = pci__fetch_cfg32(bus, slot, func, off);
    return (u8)((v >> ((off & 3) * 8)) & 0xFFU);
}
void pci__write_cfg32(u8 bus, u8 slot, u8 func, u8 off, u32 val)
{
    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (off & 0xFCU) | 0x80000000U;
    outl(PCI_CFG_ADDRESS, addr);
    outl(PCI_CFG_DATA, val);
}
void pci__write_cfg16(u8 bus, u8 slot, u8 func, u8 off, u16 val)
{
    u32 aligned = off & 0xFCU;
    u32 shift = (u32)(off & 2U) * 8U;
    u32 cur = pci__fetch_cfg32(bus, slot, func, (u8)aligned);
    cur = (cur & ~(0xFFFFU << shift)) | ((u32)val << shift);
    pci__write_cfg32(bus, slot, func, (u8)aligned, cur);
}
void pci__enable_bus_master(u8 bus, u8 slot, u8 func)
{
    u16 cmd = pci__fetch_cfg16(bus, slot, func, 0x04);
    pci__write_cfg16(bus, slot, func, 0x04, (u16)(cmd | 0x07U));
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
bool pci__enable_msi(u8 bus, u8 slot, u8 func, u8 vector, u8 apic_id)
{
    u16 st = pci__fetch_cfg16(bus, slot, func, 0x06);
    if (!(st & (1U << 4)))
        return false;
    u8 cap_ptr = pci__fetch_cfg8(bus, slot, func, 0x34) & 0xFCU;
    for (int hop = 0; hop < 32 && cap_ptr >= 0x40U; hop++)
    {
        u8 id = pci__fetch_cfg8(bus, slot, func, cap_ptr);
        if (id == 0x05U)
        {
            u16 ctrl = pci__fetch_cfg16(bus, slot, func, (u8)(cap_ptr + 2));
            u32 msg_addr = 0xFEE00000U | ((u32)apic_id << 12);
            pci__write_cfg32(bus, slot, func, (u8)(cap_ptr + 4), msg_addr);
            if (ctrl & (1U << 7))
            {
                pci__write_cfg32(bus, slot, func, (u8)(cap_ptr + 8), 0);
                pci__write_cfg16(bus, slot, func, (u8)(cap_ptr + 12), vector);
            }
            else
            {
                pci__write_cfg16(bus, slot, func, (u8)(cap_ptr + 8), vector);
            }
            ctrl = (u16)((ctrl & ~0x0070U) | 0x0001U);
            pci__write_cfg16(bus, slot, func, (u8)(cap_ptr + 2), ctrl);
            u16 cmd = pci__fetch_cfg16(bus, slot, func, 0x04);
            pci__write_cfg16(bus, slot, func, 0x04, (u16)(cmd | (1U << 10)));
            return true;
        }
        cap_ptr = pci__fetch_cfg8(bus, slot, func, (u8)(cap_ptr + 1)) & 0xFCU;
    }
    return false;
}
static bool is_intel_e1000_dev(u16 vendor, u16 device)
{
    if (vendor != 0x8086U)
        return false;
    static const u16 ids[] =
        {
            0x100EU, 0x100FU, 0x1019U, 0x107CU,
            0x10D3U, 0x10EAU, 0x10EFU, 0x1502U,
            0x153AU, 0x15B7U, 0x15B8U, 0x15F3U};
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
    static const u16 ids[] = {0x8168U, 0x8169U, 0x8161U, 0x8136U, 0x8125U, 0x2502U};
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
    u8 bsp_apic = is_apic_enabled() ? (u8)((lapic__fetch(LAPIC_ID) >> 24) & 0xFFU) : 0;
    u8 msi_vec = irq__alloc_msi_vector();
    if (pci__enable_msi(bus, slot, func, msi_vec, bsp_apic))
    {
        if (irq__register(msi_vec, fn, ctx))
        {
            if (out_vec)
                *out_vec = msi_vec;
            if (out_is_msi)
                *out_is_msi = true;
            return true;
        }
    }
    u8 irq_line = pci__fetch_cfg8(bus, slot, func, 0x3C);
    u8 irq_pin = pci__fetch_cfg8(bus, slot, func, 0x3D);
    if (irq_pin != 0 && irq_line < 16 && is_ioapic_ready())
    {
        u32 gsi = acpi__map_isa_irq(irq_line);
        if (gsi < 24)
        {
            u8 vec = (u8)(IRQ_VEC_BASE + gsi);
            if (irq__register(vec, fn, ctx))
            {
                u16 cmd = pci__fetch_cfg16(bus, slot, func, 0x04);
                pci__write_cfg16(bus, slot, func, 0x04, (u16)(cmd & ~(1U << 10)));
                ioapic__route_irq((u8)gsi, vec, bsp_apic, true);
                if (out_vec)
                    *out_vec = vec;
                if (out_is_msi)
                    *out_is_msi = false;
                return true;
            }
        }
    }
    return false;
}
void pci__init(void)
{
    blk__init();
    netdev__init();
    ata__probe_all();
    pci_dev_cnt__ = 0;
    term__print("pci: scanning PCI bus...\n");
    for (u16 bus = 0; bus < 256; bus++)
    {
        for (u8 slot = 0; slot < 32; slot++)
        {
            u16 vendor = pci__fetch_cfg16((u8)bus, slot, 0, 0);
            if (vendor == 0xFFFFU)
                continue;
            u8 hdr = pci__fetch_cfg8((u8)bus, slot, 0, 0x0E);
            u8 max_func = (hdr & 0x80U) ? 8 : 1;
            for (u8 func = 0; func < max_func; func++)
            {
                vendor = pci__fetch_cfg16((u8)bus, slot, func, 0);
                if (vendor == 0xFFFFU)
                    continue;
                u16 device = pci__fetch_cfg16((u8)bus, slot, func, 2);
                u32 class_rev = pci__fetch_cfg32((u8)bus, slot, func, 0x08);
                u8 base_class = (u8)((class_rev >> 24) & 0xFF);
                u8 sub_class = (u8)((class_rev >> 16) & 0xFF);
                u8 prog_if = (u8)((class_rev >> 8) & 0xFF);
                const char *drv_name = "none";
                if (base_class == 0x01 && sub_class == 0x01 && (prog_if & 0x80))
                {
                    drv_name = "ata-bmide";
                    u32 bar4 = pci__fetch_cfg32((u8)bus, slot, func, 0x20);
                    u16 bm_base = (u16)(bar4 & 0xFFFCU);
                    if ((bar4 & 0x1U) && bm_base != 0)
                    {
                        u16 cmd = pci__fetch_cfg16((u8)bus, slot, func, 0x04);
                        pci__write_cfg16((u8)bus, slot, func, 0x04, (u16)(cmd | 0x05U));
                        ata__init_bmide(bm_base);
                    }
                }
                else if (base_class == 0x01 && sub_class == 0x06 && prog_if == 0x01)
                {
                    drv_name = "ahci";
                    term__print("pci: AHCI SATA controller initialized\n");
                    ahci__init_dev((u8)bus, slot, func);
                }
                else if (base_class == 0x01 && sub_class == 0x08 && prog_if == 0x02)
                {
                    drv_name = "nvme";
                    term__print("pci: NVMe SSD controller initialized\n");
                    nvme__init_dev((u8)bus, slot, func);
                }
                else if (base_class == 0x0C && sub_class == 0x03 && prog_if == 0x30)
                {
                    drv_name = "xhci";
                    term__print("pci: xHCI USB controller initialized\n");
                    xhci__init_dev((u8)bus, slot, func);
                }
                if (is_intel_e1000_dev(vendor, device))
                {
                    drv_name = "e1000";
                    term__print("pci: Intel PRO / 1000 (e1000) initialized\n");
                    e1000__init_dev((u8)bus, slot, func);
                }
                else if (is_realtek_r8169_dev(vendor, device))
                {
                    drv_name = "r8169";
                    term__print("pci: Realtek RTL8168/8169 GbE initialized\n");
                    r8169__init_dev((u8)bus, slot, func);
                }
                else if (vendor == 0x1AF4U && (device == 0x1000U || device == 0x1041U))
                {
                    drv_name = "virtio-net";
                    term__print("pci: VirtIO-net controller initialized\n");
                    vnet__init_dev((u8)bus, slot, func);
                }
                else if (vendor == 0x1AF4U && (device == 0x1001U || device == 0x1042U))
                {
                    drv_name = "virtio-blk";
                    term__print("pci: VirtIO-blk storage controller initialized\n");
                    virtio_blk__init_dev((u8)bus, slot, func);
                }
                else if (vendor == 0x1AF4U && (device == 0x1005U || device == 0x1044U))
                {
                    drv_name = "virtio-rng";
                    term__print("pci: VirtIO-RNG entropy device initialized\n");
                    virtio_rng__init_dev((u8)bus, slot, func);
                }
                if (pci_dev_cnt__ < PCI_MAX_CACHED_DEVS)
                {
                    struct pci_dev_info *ent = &pci_devs__[pci_dev_cnt__++];
                    ent->bus_ = (u8)bus;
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
}

// end