// dhcp.h
// last updated: 19/11/2026
#pragma once
#include "types.h"
bool dhcp__rx_hook(const u8 *data, u16 len);
bool dhcp__acquire(void);

// end