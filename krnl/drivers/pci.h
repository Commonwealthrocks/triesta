// pci.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#define PCI_CFG_ADDRESS 0xCF8
#define PCI_CFG_DATA 0xCFC
u32 pci__fetch_cfg32(u8 bus, u8 slot, u8 func, u8 off);
u16 pci__fetch_cfg16(u8 bus, u8 slot, u8 func, u8 off);
void pci__init(void);

// end