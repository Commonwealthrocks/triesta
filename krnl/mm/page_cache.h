// page_cache.h
// last updated: 16/12/2026
#pragma once
#include "types.h"
struct vfs_node;
u32 page_cache__count(void);
u64 page_cache__acquire(struct vfs_node *node, u64 pg_idx, u32 valid_bytes);
void page_cache__sync_read(u32 dev, u32 ino, u64 off, u32 len, u8 *dst);
void page_cache__sync_write(u32 dev, u32 ino, u64 off, u32 len, const u8 *src);
void page_cache__truncate(u32 dev, u32 ino, u64 new_len);
void page_cache__reap_unused(void);
int page_cache__shrink(int max_pages);

// end