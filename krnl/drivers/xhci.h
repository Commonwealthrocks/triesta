// xhci.h
// last updated: 19/11/2026
#pragma once
#include "types.h"
void xhci__init_dev(u8 bus, u8 slot, u8 func);
void xhci__poll(void);

// end