// bcache.h
// last updated: 26/12/2026
#pragma once
#include "types.h"
void bcache__init(void);
int bcache__read_sects(int drive, u64 lba, u8 cnt, u8 *buf);
int bcache__read_bytes(int drive, u64 lba, u32 byte_off, u32 len, u8 *buf);
int bcache__write_sects(int drive, u64 lba, u8 cnt, const u8 *buf);
int bcache__write_bytes(int drive, u64 lba, u32 byte_off, u32 len, const u8 *buf);
void bcache__flush(void);
void bcache__flush_drive(int drive);
void bcache__invalidate_drive(int drive);
int bcache__shrink(int max_blocks);
int bcache__shrink_ex(int max_blocks, bool allow_dirty_io);
int bcache__block_count(void);

// end