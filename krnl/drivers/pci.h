// pci.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
#define PCI_CFG_ADDRESS 0xCF8
#define PCI_CFG_DATA 0xCFC
struct pci_dev_info
{
    u8 bus_;
    u8 slot_;
    u8 func_;
    u16 vendor_;
    u16 device_;
    u8 base_class_;
    u8 sub_class_;
    u8 prog_if_;
    const char *driver_;
};
bool is_pci_ecam_active(void);
u32 pci__fetch_ext_cfg32(u8 bus, u8 slot, u8 func, u16 off);
void pci__write_ext_cfg32(u8 bus, u8 slot, u8 func, u16 off, u32 val);
u8 pci__fetch_cfg8(u8 bus, u8 slot, u8 func, u8 off);
u16 pci__fetch_cfg16(u8 bus, u8 slot, u8 func, u8 off);
u32 pci__fetch_cfg32(u8 bus, u8 slot, u8 func, u8 off);
void pci__write_cfg8(u8 bus, u8 slot, u8 func, u8 off, u8 val);
void pci__write_cfg16(u8 bus, u8 slot, u8 func, u8 off, u16 val);
void pci__write_cfg32(u8 bus, u8 slot, u8 func, u8 off, u32 val);
void pci__enable_bus_master(u8 bus, u8 slot, u8 func);
bool pci__fetch_bar(u8 bus, u8 slot, u8 func, int bar_idx, u64 *out_phys, bool *out_is_io);
bool pci__fetch_bar_size(u8 bus, u8 slot, u8 func, int bar_idx, u64 *out_phys, u64 *out_size, bool *out_is_io);
bool pci__enable_msix_vecs(u8 bus, u8 slot, u8 func, u8 base_vec, int count, u32 apic_id);
bool pci__enable_msix(u8 bus, u8 slot, u8 func, u8 vector, u32 apic_id);
bool is_pci_msix_enabled(u8 bus, u8 slot, u8 func);
bool pci__enable_msi(u8 bus, u8 slot, u8 func, u8 vector, u8 apic_id);
bool pci__setup_irq(u8 bus, u8 slot, u8 func, void (*fn)(void *), void *ctx, u8 *out_vec, bool *out_is_msi);
int pci__fetch_devs(struct pci_dev_info *out, int max_devs);
void pci__init_ecam(void);
void pci__init(void);

// end