// ata.h
// last updated: 19/11/2026
#pragma once
#include "types.h"
void ata__init_bmide(u16 bm_base);
void ata__probe_all(void);
int ata__read_sects(int drive, u32 lba, u8 sec_cnt, u8 *buf);
int ata__read_sects_contig(int drive, u32 lba, u8 sec_cnt, u8 *buf);
int ata__write_sects(int drive, u32 lba, u8 sec_cnt, const u8 *buf);
void ata__flush_cache(int drive);

// end