// pci.c
// last updated: 17/11/2026
#include "pci.h"
#include "core/io.h"
#include "drivers/ata.h"
#include "drivers/e1000.h"
#include "drivers/terminal.h"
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
void pci__init(void)
{
    term__print("pci: scanning PCI bus...\n");
    for (u16 bus = 0; bus < 256; bus++)
    {
        for (u8 slot = 0; slot < 32; slot++)
        {
            u16 vendor = pci__fetch_cfg16((u8)bus, slot, 0, 0);
            if (vendor == 0xFFFFU)
                continue;
            for (u8 func = 0; func < 8; func++)
            {
                vendor = pci__fetch_cfg16((u8)bus, slot, func, 0);
                if (vendor == 0xFFFFU)
                    continue;
                u16 device = pci__fetch_cfg16((u8)bus, slot, func, 2);
                u32 class_rev = pci__fetch_cfg32((u8)bus, slot, func, 0x08);
                u8 base_class = (u8)((class_rev >> 24) & 0xFF);
                u8 sub_class = (u8)((class_rev >> 16) & 0xFF);
                u8 prog_if = (u8)((class_rev >> 8) & 0xFF);
                if (base_class == 0x01 && sub_class == 0x01 && (prog_if & 0x80))
                {
                    u32 bar4 = pci__fetch_cfg32((u8)bus, slot, func, 0x20);
                    u16 bm_base = (u16)(bar4 & 0xFFFCU);
                    if ((bar4 & 0x1U) && bm_base != 0)
                    {
                        u16 cmd = pci__fetch_cfg16((u8)bus, slot, func, 0x04);
                        u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | 0x04U | 0x80000000U;
                        outl(PCI_CFG_ADDRESS, addr);
                        outw(PCI_CFG_DATA, (u16)(cmd | 0x05U));
                        ata__init_bmide(bm_base);
                    }
                }
                if (vendor == 0x8086 && device == 0x100E)
                {
                    term__print("pci: Intel PRO / 1000 (e1000) initialized\n");
                    u16 cmd = pci__fetch_cfg16((u8)bus, slot, func, 0x04);
                    u32 addr = ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | 0x04U | 0x80000000U;
                    outl(PCI_CFG_ADDRESS, addr);
                    outw(PCI_CFG_DATA, (u16)(cmd | (1 << 2)));
                    e1000__init_dev((u8)bus, slot, func);
                }
            }
        }
    }
}

// end