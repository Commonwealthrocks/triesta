// virtio_rng.h
// last updated: 02/12/2026
#pragma once
#include "types.h"
void virtio_rng__init_dev(u8 bus, u8 slot, u8 func);
bool virtio_rng__is_ready(void);
int virtio_rng__fetch_bytes(u8 *out_buf, u32 len);

// end