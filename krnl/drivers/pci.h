// pci.h
// last updated: 19/11/2026
#pragma once
#include "types.h"
#define PCI_CFG_ADDRESS 0xCF8
#define PCI_CFG_DATA 0xCFC
u8 pci__fetch_cfg8(u8 bus, u8 slot, u8 func, u8 off);
u16 pci__fetch_cfg16(u8 bus, u8 slot, u8 func, u8 off);
u32 pci__fetch_cfg32(u8 bus, u8 slot, u8 func, u8 off);
void pci__write_cfg16(u8 bus, u8 slot, u8 func, u8 off, u16 val);
void pci__write_cfg32(u8 bus, u8 slot, u8 func, u8 off, u32 val);
void pci__enable_bus_master(u8 bus, u8 slot, u8 func);
bool pci__fetch_bar(u8 bus, u8 slot, u8 func, int bar_idx, u64 *out_phys, bool *out_is_io);
bool pci__enable_msi(u8 bus, u8 slot, u8 func, u8 vector, u8 apic_id);
bool pci__setup_irq(u8 bus, u8 slot, u8 func, void (*fn)(void *), void *ctx, u8 *out_vec, bool *out_is_msi);
void pci__init(void);

// end