// bcache.h
// last updated: 18/11/2026
#pragma once
#include "types.h"
void bcache__init(void);
int bcache__read_sects(int drive, u32 lba, u8 cnt, u8 *buf);
int bcache__read_bytes(int drive, u32 lba, u32 byte_off, u32 len, u8 *buf);
int bcache__write_sects(int drive, u32 lba, u8 cnt, const u8 *buf);
void bcache__flush(void);
int bcache__shrink(int max_blocks);

// end