// uacpi_bridge.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
void uacpi_bridge__init(void);
bool is_uacpi_ready(void);
bool uacpi_bridge__route_pci_irq(u8 bus, u8 slot, u8 pin, u32 *out_gsi, bool *out_level, bool *out_low);
bool uacpi_bridge__shutdown(void);
bool uacpi_bridge__reboot(void);
void uacpi_bridge__poll_work(void);
int uacpi_bridge__fetch_prt_cnt(void);

// end